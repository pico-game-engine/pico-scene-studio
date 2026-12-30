# Appended to king.py at export. Keep the scene in independent strips so a
# fragmented heap does not need a contiguous second screen-sized allocation.
import framebuf
from time import ticks_ms, ticks_diff
from picoware.system.vector import Vector
from picoware.system.buttons import (BUTTON_I, BUTTON_S, BUTTON_H, BUTTON_M,
                                     BUTTON_L, BUTTON_ESCAPE, BUTTON_BACK)

adv_game = adv_file = adv_canvas = adv_buffer = adv_layers = adv_base = adv_lens = None
adv_cache_room = True
adv_keys = {BUTTON_I: BAG, BUTTON_S: SAVE, BUTTON_H: HINT, BUTTON_M: 11,
         BUTTON_L: LOAD, BUTTON_ESCAPE: CANCEL}


def adv_record(n):
    return adv_at(adv_index[n])


def adv_story(n):
    return adv_record(n) if n < 13 else adv_at(adv_rooms[n-13])


def adv_at(offset):
    adv_file.seek(adv_origin + offset)
    return json.loads(adv_file.readline())


def adv_asset(at, length):
    adv_file.seek(adv_origin + at)
    data = adv_file.read(length)
    if len(data) != length:
        raise ValueError("Incomplete adventure image")
    return data


def adv_read_into(data):
    if adv_file.readinto(data) != len(data):
        raise ValueError("Incomplete adventure image")


def adv_pixels(length):
    # One-shot overlays are drawn after compositing the scene. The strip
    # is free until the next draw, even on a fragmented heap.
    data = memoryview(adv_buffer)[:length]
    if len(data) != length:
        raise ValueError("Incomplete adventure image")
    adv_read_into(data)
    return data


def adv_texture(pool, at, w, h, flip=False, poses=False):
    # A layer only displays one frame at a time. Never reuse a buffer
    # still displayed by another layer.
    key = -1-at if flip else at
    for i, entry in enumerate(pool):
        if entry[0] == key:
            if i:
                pool.insert(0, pool.pop(i))
            return entry[2]
    size = w*h
    entry = None
    spare = pool and pool[-1][0] is None
    # mem_free scans the heap. A low reading from the previous frame can
    # rule out optional growth. Always recheck before allocating an extra pose.
    if not pool or (not spare and len(pool) < 8 and adv_cache_room and gc.mem_free() > 35000+size):
        while True:
            try:
                data = bytearray(size)
                entry = [key, data, framebuf.FrameBuffer(data, w, h, framebuf.GS8)]
                break
            except MemoryError:
                data = None
                if pool:
                    break
                # A newly visible actor takes priority over cached scenery.
                if not adv_base:
                    raise
                adv_base.pop()
                gc.collect()
    if entry is None:
        # Keep part of an oversize sequential loop pinned, but retire the
        # least recently used pose when switching between actor animations.
        entry = pool.pop(-1 if spare or poses else 0)
        entry[0] = key
        data = entry[1]
    adv_file.seek(adv_origin + at)
    adv_read_into(data)
    if flip:
        for i in range(0, w*h, w):
            for j in range(w//2):
                k = i+w-j-1
                data[i+j], data[k] = data[k], data[i+j]
    pool.insert(0, entry)
    return entry[2]


def adv_reserve():
    # Reserve small visible loops once gameplay begins. The title still
    # needs enough contiguous heap for Picoware to initialize audio.
    gc.collect()
    layers = sorted(adv_layers, key=lambda a: a[3]*a[4])
    for layer in layers:
        pool = layer[9]
        if not pool:
            continue
        w, h = layer[3:5]
        size = w*h
        count = layer[10]
        if count > 8 or size*count > 8192:
            continue
        while len(pool) < count and gc.mem_free() > 35000+size:
            try:
                data = bytearray(size)
                pool.append([None, data, framebuf.FrameBuffer(data, w, h, framebuf.GS8)])
            except MemoryError:
                break
    # Allocate in rounds so that an early actor cannot take all of the
    # available RAM. Leave room for dialogue, saves and a new visible layer.
    for n in range(2,9):
        for layer in layers:
            actor, w, h, pool = layer[0], layer[3], layer[4], layer[9]
            if not pool or len(pool)>=n or n>layer[10]:
                continue
            if actor!=0 and not (6<=actor<16 and n<=3):
                continue
            if gc.mem_free()>28000+w*h:
                try:
                    data = bytearray(w*h)
                    pool.append([None, data, framebuf.FrameBuffer(data, w, h, framebuf.GS8)])
                    # The built-in cast alternates poses 0 and 1 while
                    # idle. Fetch the other pose before the first tick.
                    if actor and n==2 and layer[7] in (0,1):
                        adv_texture(pool, layer[5]+(1-layer[7])*w*h, w, h)
                except MemoryError:
                    return


def adv_scene(number):
    global adv_stage, adv_layers, adv_base, adv_backing, adv_lens, adv_previous
    global adv_bottom, adv_cache_room
    adv_cache_room = True
    adv_lens, adv_layers, adv_base, adv_previous = [], [], [], None
    gc.collect()
    room, tracks = adv_record(17+number) if number < 13 else adv_at(adv_stages[number-13])
    adv_backing = adv_index[13] + room*76800 if room >= 0 else None
    for actor, x, y, w, h, addr, count in tracks:
        adv_layers.append([actor, x, y, w, h, addr, None, None, None, [], count])
    if not adv_game.blank and (not tracks or tracks[-1][0] != 0):
        adv_layers.append([0, 0, 0, 44, 56, adv_index[14], None, None, None, [], 46])
    front = [16+i for i, loop in enumerate(adv_game.place.get('loops', ()))
             if len(loop)>3 and loop[3].get('front')]
    if front:
        adv_layers.sort(key=lambda layer: layer[0] in front)
    # Cache the walking area first. Leave space for the repeating poses
    # instead of filling the heap with the static top of the room.
    adv_bottom = 14 if adv_game.y>224 or any(a[0] and a[2]+a[4]>224 for a in adv_layers) else 13
    while adv_backing is not None and len(adv_base)<adv_bottom-4 and gc.mem_free()>70000:
        try:
            adv_base.append(adv_asset(adv_backing+(adv_bottom-len(adv_base))*5120,5120))
        except MemoryError:
            gc.collect()
            break
    adv_stage = number


def adv_mask(y, h):
    return ((1 << max(0, (y+h+15)//16)) - (1 << max(0, y//16))) & 32767


def adv_world(draw, view, motion, dirty):
    # Erase old bounds and composite every layer intersecting the changed
    # scanlines. This keeps foreground Pip intact while an NPC walks behind him.
    shot = motion.get('shot')
    if shot or (adv_previous and adv_previous[1].get('shot')):
        dirty = 32767
    poses, offsets = motion['poses'], motion['offsets']
    for layer in adv_layers:
        actor, x, y, w, h, base, old, prev, image, pool, count = layer
        x += offsets.get(actor, 0)
        y += motion["rise"].get(actor, 0)
        if actor == 0:
            x, y = view[1]-22+offsets.get(0, 0), view[2]-56+motion["rise"].get(0, 0)
        frame = poses[actor]
        flip = actor in motion['mirrored']
        changed = prev != frame or (adv_previous and flip != (actor in adv_previous[1]['mirrored']))
        if old is None or old[0] != x or old[1] != y or changed:
            if old:
                dirty |= adv_mask(old[1], h)
            dirty |= adv_mask(y, h)
            layer[6] = (x, y)
            if changed:
                layer[8] = None if frame < 0 else adv_texture(pool, base+frame*w*h, w, h, flip, actor==0 or 6<=actor<16)
                layer[7] = frame
    focus = motion['focus']
    old_focus = adv_previous[1]['focus'] if adv_previous else []
    if focus != old_focus:
        for point in (focus,old_focus):
            if point:
                dirty |= adv_mask(point[1]-14,36)
    speech = motion['speech']
    before = adv_previous[1]['speech'] if adv_previous else []
    if speech != before:
        for caption in (before, speech):
            if caption:
                dirty |= adv_mask(caption[1], LINE_HEIGHT*len(caption[3]))
    face = motion.get('face', -1)
    old_face = adv_previous[1].get('face', -1) if adv_previous else -1
    frame = None
    if old_face >= 0:
        dirty |= adv_mask(4 if before[1] > 100 else 172, 64)
    if face >= 0:
        face_y = 4 if speech[1] > 100 else 172
        dirty |= adv_mask(face_y, 64)
        for layer in adv_layers:
            if layer[0] == face:
                frame = layer
    for i in range(15):
        if not dirty & (1 << i):
            continue
        top = i*16
        if adv_backing is None:
            adv_canvas.fill(0)
        elif 0 <= adv_bottom-i < len(adv_base):
            adv_buffer[:] = adv_base[adv_bottom-i]
        else:
            adv_file.seek(adv_origin + adv_backing+5120*i)
            adv_read_into(adv_buffer)
        for layer in adv_layers:
            x, y = layer[6]
            if layer[8] is not None and y < top+16 and y+layer[4] > top:
                adv_canvas.blit(layer[8], x, y-top, 227)
        if shot:
            dx = shot.get('dx', 0)
            if dx:
                adv_canvas.scroll(dx, 0)
                adv_canvas.fill_rect(0 if dx>0 else 320+dx,0,abs(dx),16,0)
            if shot.get('flash'):
                for line in range(0,16,3):
                    adv_canvas.hline(0,line,320,255)
            for x,y,r in shot.get('stars',()):
                if top-r <= y < top+16+r:
                    adv_canvas.hline(x-r+dx,y-top,2*r+1,255)
                    adv_canvas.vline(x+dx,y-top-r,2*r+1,252)
        if focus and focus[1]-14 < top+16 and focus[1]+22 > top:
            if adv_game.blank:
                adv_canvas.hline(focus[0]-5,focus[1]-top,11,255)
                adv_canvas.vline(focus[0],focus[1]-5-top,11,255)
            else:
                adv_canvas.blit(adv_texture(adv_lens,adv_index[34],36,36),focus[0]-14,focus[1]-14-top,227)
        if frame and frame[8] and face_y < top+16 and face_y+64 > top:
            adv_canvas.fill_rect(4, face_y-top, 64, 64, 255)
            adv_canvas.fill_rect(5, face_y+1-top, 62, 62, 0)
            adv_canvas.blit(frame[8], 36-frame[3]//2, face_y+32-frame[4]//2-top, 227)
        if speech and speech[1] < top+16 and speech[1]+len(speech[3])*LINE_HEIGHT > top:
            adv_speech(speech, top)
        draw.image_bytearray(Vector(0, top), Vector(320, 16), adv_buffer)
    return dirty


def adv_icon(draw, n, x, y):
    adv_file.seek(adv_origin + adv_index[15]+n*1024)
    draw.image_bytearray(Vector(x, y), Vector(32, 32), adv_pixels(1024))


# Panels follow the 13 stage records in the asset table. Stream them through
# the existing scratch strip so the bag never requires a 40 KB allocation.
def adv_panel(draw, bag=False):
    height = 128 if bag else 80
    adv_file.seek(adv_origin + adv_index[31 if bag else 30])
    for y in range(320-height,320,16):
        adv_read_into(adv_buffer)
        draw.image_bytearray(Vector(0,y),Vector(320,16),adv_buffer)


def adv_rail(draw, view):
    # Repaint just the inlaid top rail as Pip passes each location.
    data = memoryview(adv_buffer)[:3200]
    data[:] = adv_rail_art
    rail = adv_canvas
    for x in view[9]:
        rail.blit(adv_marks[0],x-5,0,227)
    rail.blit(adv_marks[1],view[1]-5,0,227)
    draw.image_bytearray(Vector(0,240),Vector(320,10),data)


def adv_caption(draw, pos, line, ink, size=1):
    draw.text(pos,line,ink,size)
    if size:
        draw.text(Vector(pos.x+1,pos.y),line,ink,size)


def adv_grid(draw, view, bag):
    cursor = view[7]
    if adv_game.blank:
        draw.fill_rectangle(Vector(0,192),Vector(320,128),0)
        first = cursor//12*12
        for i in range(first, min(first+12, len(bag))):
            x, y = 29+i%6*45, 223+((i-first)//6)*37
            if i==cursor:
                draw.fill_rectangle(Vector(x-2,y-2),Vector(36,36),0xffff)
            if bag[i] < 0:
                draw.fill_rectangle(Vector(x,y),Vector(32,32),0)
                adv_caption(draw,Vector(x+12,y+8),'X',0xffff)
            else:
                adv_icon(draw,bag[i],x,y)
        adv_caption(draw,Vector(16,202),view[4][:35],0xffff)
        adv_caption(draw,Vector(24,296),view[6][cursor],0xffff)
        adv_caption(draw,Vector(254,296),'%d/%d' % (cursor+1,len(bag)),0xffff)
        return
    adv_panel(draw,True)
    adv_caption(draw,Vector(160-len(view[4])*4,203),view[4],0x8025,1)
    first = cursor//12*12
    for i in range(first, min(first+12, len(bag))):
        x, y = 29+i%6*45, 223+((i-first)//6)*37
        draw.fill_rectangle(Vector(x-2,y-2),Vector(36,36),0x8006 if i==cursor else 0xb326)
        adv_icon(draw,bag[i],x,y)
        if i==cursor:
            adv_caption(draw,Vector(x-10,y+9),'>',0x8006,1)
    adv_caption(draw,Vector(24,296),view[6][cursor],0x2804,1)
    adv_caption(draw,Vector(254,296),'%d/%d' % (cursor+1,len(bag)),0x8006,1)



def adv_speech(speech, top):
    x, y, c, lines = speech
    # Map transparent, outline and ink indices into the room's RGB332 palette.
    adv_palette.pixel(2, 0, ((c >> 16) & 224) | ((c >> 11) & 28) | ((c >> 6) & 3))
    for line in lines:
        if y < top+16 and y+LINE_HEIGHT > top:
            width = text_width(line)
            left = max(4, min(316-width, x-width//2))
            for char in line:
                i = ord(char)-32
                w = _ADVANCES[i]
                if i not in adv_letters:
                    adv_letters[i] = framebuf.FrameBuffer(glyph(i), w, LINE_HEIGHT, framebuf.GS8)
                adv_canvas.blit(adv_letters[i], left, y-top, 227, adv_palette)
                left += w
        y += LINE_HEIGHT


def adv_reward(draw, card, previous):
    n, caption, age = card
    # Open a gold frame from the middle out, then only move the sparkles.
    if not previous or previous[0] != n or previous[2] < 3:
        h = min(4,age+1)*38
        top = 110-h//2
        draw.fill_rectangle(Vector(53,top-3),Vector(214,h+6),0xfe87)
        adv_file.seek(adv_origin + adv_index[16]+31616*n+208*((152-h)//2))
        for row in range(0,h,8):
            count = min(8,h-row)
            draw.image_bytearray(Vector(56,top+row),Vector(208,count),adv_pixels(208*count))
        if age >= 3:
            draw.fill_rectangle(Vector(53,189),Vector(214,22),0x20a6)
            draw.text(Vector(160-len(caption)*4,194),caption,0xfe87,1)
    if age >= 3:
        for x in (53,264):
            draw.fill_rectangle(Vector(x,34),Vector(3,152),0xfe87)
            draw.fill_rectangle(Vector(x,34+(age*11+x)%144),Vector(3,7),0xffff)


def adv_paint(draw):
    global adv_collect_at, adv_cache_room
    adv_draw(draw)
    # Collect between frames, once the draw locals have gone out of scope.
    # Leave room for the next input and draw without collecting every frame
    # when a large room's live objects already occupy most of the heap.
    free = gc.mem_free()
    if free < adv_collect_at:
        gc.collect()
        free = gc.mem_free()
        adv_collect_at = min(8192, free//2)
    elif free >= 16384:
        adv_collect_at = 8192
    adv_cache_room = free > 35000


def adv_draw(draw):
    global adv_previous
    view = adv_game.view()
    if view[0] != adv_stage:
        adv_scene(view[0])
    motion = adv_game.motion(True)
    bag, card = motion['bag'], motion['card']
    previous = adv_previous
    if card:
        adv_reward(draw, card, previous[1]['card'] if previous else [])
        if not previous or not previous[1]['card']:
            adv_hud(draw, view, motion)
    elif bag:
        if previous and previous[1]['bag'] and view == previous[0]:
            return
        # A quick I after a pickup can interrupt the floating icon or a
        # close-up. Restore those pixels before freezing the room behind the bag.
        if not previous or not previous[1]['bag']:
            dirty = 32767 if not previous or previous[1]['card'] else 0
            if previous and previous[1]['loot']:
                dirty |= adv_mask(4,44)
            adv_world(draw, view, motion, dirty)
        adv_grid(draw, view, bag)
    else:
        dirty = 32767 if not previous or previous[1]['card'] else 0
        if previous:
            before = previous[1]
            if before['bag']:
                dirty |= adv_mask(192,48)
            if before['loot'] != motion['loot']:
                dirty |= adv_mask(4,44)
        dirty = adv_world(draw, view, motion, dirty)
        hud = (not previous or previous[1]['card']
               or motion['portrait'] != previous[1]['portrait'])
        if not hud:
            for i in range(4, len(view)):
                if view[i] != previous[0][i]:
                    hud = True
                    break
        moving = not adv_game.blank and not hud and view[1] != previous[0][1]
        if not dirty and not hud and not moving:
            return
        if motion['loot']:
            for j, item in enumerate(motion['loot']):
                adv_icon(draw, item, 160-len(motion['loot'])*18+j*36, 10)
        # Crossing a hotspot changes one prompt, not the whole parchment.
        if (not adv_game.blank and hud and previous and not previous[1]['card'] and not view[6] and not view[8]
                and view[4] == previous[0][4] and view[6:] == previous[0][6:]
                and motion['portrait'] == previous[1]['portrait']):
            draw.image_bytearray(Vector(80,272),Vector(240,16),adv_prompt_art)
            adv_prompt(draw,view[5])
            adv_rail(draw,view)
        elif hud:
            adv_hud(draw, view, motion)
        elif moving:
            adv_rail(draw,view)
    if not view[10] and (not previous or previous[0][10]):
        adv_reserve()
    adv_previous = view, motion
    draw.swap()


def adv_prompt(draw,body):
    adv_caption(draw,Vector(82,272),body,0x2804,1 if len(body)<=27 else 0)


def adv_hud(draw, view, motion):
    scene, x, y, pose, head, body, rows, cursor, speaking, markers, title = view
    portrait = motion['portrait']
    if adv_game.blank:
        draw.fill_rectangle(Vector(0,240),Vector(320,80),0)
        if not rows and (not speaking or motion['speech']):
            if body and not speaking:
                adv_caption(draw,Vector(18,272),body,0xffff,1 if len(body)<=27 else 0)
            return
        ink = wine = 0xffff
    else:
        adv_panel(draw)
        ink, wine = 0x2804, 0x8006
    left = 82 if portrait >= 0 else 18
    if portrait >= 0:
        adv_file.seek(adv_origin + adv_index[32]+3600*portrait)
        draw.image_bytearray(Vector(13,252),Vector(60,60),adv_pixels(3600))
    adv_caption(draw,Vector(left,253),head,wine,1 if len(head)<29 else 0)
    if rows:
        first = max(0, min(len(rows)-3, cursor-1))
        draw.text(Vector(268,254),'%d/%d' % (cursor+1,len(rows)),wine)
        for j in range(first,min(first+3,len(rows))):
            top = 268+(j-first)*15
            if j==cursor and not adv_game.blank:
                draw.fill_rectangle(Vector(16,top),Vector(286,15),wine)
            adv_caption(draw,Vector(20,top+1),('> ' if j==cursor else '  ')+rows[j],
                      0xffd5 if j==cursor and not adv_game.blank else ink,1)
    elif motion['speech'] or scene==12:
        draw.fill_rectangle(Vector(82,274),Vector(204,1),0xb387)
        adv_caption(draw,Vector(82,282),'Enter   Skip spell' if scene==12 else 'Enter   Continue',ink,1)
    elif speaking:
        lines = ['']
        for word in body.split():
            test = (lines[-1]+' '+word).strip()
            if draw.len(test) > 273:
                lines.append(word)
            else:
                lines[-1] = test
        for j in range(len(lines)):
            draw.text(Vector(18,269+j*14), lines[j], ink)
        draw.text(Vector(294,299),'>',wine)
    else:
        adv_rail(draw,view)
        adv_prompt(draw,body)
        draw.text(Vector(82,296),'I Bag  H Hint  M Look  Esc Journal',wine)



def adv_sound(vm):
    if adv_game.shot.get('sound') and not adv_game.heard:
        # Keep audio out of the paint path. Repaints and seeks are silent.
        adv_game.heard = True
        try:
            if vm.audio is not None:
                from picoware.system.audio import AudioNote
                vm.audio.play_note(AudioNote(880,880,50))
        except (AttributeError,RuntimeError,ImportError,MemoryError,OSError):
            pass


def adv_start(vm, offset=0, room=None, flags=None, button=None):
    if adv_file is not None:
        adv_stop(vm)
    try:
        return adv_open(vm, offset, room, flags, button)
    except:
        adv_stop(vm)
        raise


def adv_open(vm, offset, room, flags, button):
    global adv_origin, adv_collect_at
    adv_origin = offset
    adv_collect_at = 8192
    global adv_file, adv_game, adv_index, adv_stage, adv_canvas, adv_buffer, adv_held, adv_last, adv_tick
    if int(vm.draw.size.x) != 320 or int(vm.draw.size.y) != 320:
        return False
    stem = __file__.rsplit('.', 1)[0]
    adv_file = open(stem+'.dat', 'rb')
    adv_file.seek(adv_origin)
    adv_index = json.loads(adv_file.readline())
    adv_stage = adv_held = -1
    adv_last = adv_tick = ticks_ms()
    adv_buffer = bytearray(5120)
    adv_canvas = framebuf.FrameBuffer(adv_buffer, 320, 16, framebuf.GS8)
    global adv_letters, adv_palette, adv_marks, _down
    _down = False
    global adv_rail_art, adv_prompt_art
    global adv_rooms, adv_stages
    info, adv_rooms, adv_stages = adv_record(35)
    adv_rail_art = adv_prompt_art = adv_marks = None
    if not info.get('blank'):
        adv_rail_art = adv_asset(adv_index[30],3200)
        # Only the right side is blank. Keep the portrait on the left intact.
        adv_prompt_art = bytearray(240*16)
        adv_file.seek(adv_origin + adv_index[30]+320*32)
        adv_read_into(adv_buffer)
        for row in range(16):
            adv_prompt_art[row*240:(row+1)*240] = adv_buffer[row*320+80:(row+1)*320]
        adv_marks = [framebuf.FrameBuffer(bytearray(adv_asset(adv_index[33]+110*i,110)),11,10,framebuf.GS8)
                  for i in range(2)]
    adv_letters = {}
    adv_palette = framebuf.FrameBuffer(bytearray((227, 0, 255)), 3, 1, framebuf.GS8)
    if room is not None:
        info['flow'] = True
    adv_game = Game(adv_story, stem+'.sav', info, room)
    if room is not None:
        adv_game.flags = list(flags or ())
        adv_held = adv_key(vm.button if button is None else button)
    adv_paint(vm.draw)
    return True


def adv_key(key):
    return key if 0 <= key <= 4 else adv_keys.get(key, -1)


# picocalc_keys.py supplies the pressed key until its matching release.
# Only a direction consumed in free play should survive an empty FIFO poll.
def adv_run(vm, button=None):
    global adv_held, adv_last, adv_tick, _down
    key = vm.button if button is None else button
    if key == BUTTON_BACK:
        vm.back()
        return
    k = adv_key(key)
    now = ticks_ms()
    prior, adv_held = adv_held, k
    if k < 0 and adv_game.pose in (1, 2, 3, 7, 8, 9) and (button is not None or ticks_diff(now, adv_last) >= 140):
        k = IDLE
    if k == prior and (k >= OK or adv_game.menu or ticks_diff(now, adv_last) < 42):
        k = -1
    tick = ticks_diff(now, adv_tick) >= TICK_MS
    if tick:
        adv_game.key(TICK)
        adv_tick = now
    if k >= 0:
        adv_last = now
        adv_game.key(k)
    _down = 0 <= adv_held < 4 and not adv_game.pages and not adv_game.menu
    if tick or k >= 0:
        adv_sound(vm)
        adv_paint(vm.draw)


def adv_stop(vm):
    global _down, adv_index, adv_rooms, adv_stages
    adv_index = adv_rooms = adv_stages = None
    _down = None
    global adv_file, adv_game, adv_canvas, adv_buffer, adv_layers, adv_lens, adv_base, adv_previous
    global adv_letters, adv_palette, adv_marks
    global adv_rail_art, adv_prompt_art
    adv_rail_art = adv_prompt_art = adv_letters = adv_palette = adv_marks = None
    global _FONT
    _FONT = {}
    file = adv_file
    adv_file = adv_game = adv_canvas = adv_buffer = adv_layers = adv_lens = adv_base = adv_previous = None
    if file is not None:
        file.close()
    gc.collect()
