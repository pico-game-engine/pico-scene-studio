# Appended to king.py at export. Keep the scene in independent strips so a
# fragmented heap does not need a contiguous second screen-sized allocation.
import framebuf
from time import ticks_ms, ticks_diff
from picoware.system.vector import Vector
from picoware.system.buttons import (BUTTON_I, BUTTON_S, BUTTON_H, BUTTON_M,
                                     BUTTON_L, BUTTON_ESCAPE, BUTTON_BACK)

_game = _file = _canvas = _buffer = _layers = _base = _cache = None
_keys = {BUTTON_I: BAG, BUTTON_S: SAVE, BUTTON_H: HINT, BUTTON_M: 11,
         BUTTON_L: LOAD, BUTTON_ESCAPE: CANCEL}


def _record(n):
    _file.seek(_index[n])
    return json.loads(_file.readline())


def _asset(at, length):
    _file.seek(at)
    return _file.read(length)


def _texture(at, w, h):
    # Limit the cache to this stage. Active textures remain alive in _layers.
    if at in _cache:
        return _cache[at]
    if len(_cache) >= 16 or gc.mem_free() < 35000:
        _cache.clear()
        gc.collect()
    data = bytearray(w*h)
    _file.seek(at)
    _file.readinto(data)
    image = framebuf.FrameBuffer(data, w, h, framebuf.GS8)
    _cache[at] = image
    return image


def _scene(number):
    global _stage, _layers, _base, _backing, _cache, _previous
    _cache, _layers, _base, _previous = {}, [], [], None
    gc.collect()
    room, tracks = _record(17+number)
    _backing = _index[13] + room*76800
    for actor, x, y, w, h, addr, count in tracks:
        _layers.append([actor, x, y, w, h, addr, None, None, None])
    _layers.append([0, 0, 0, 44, 56, _index[14], None, None, None])
    # Load from the floor up. Even with a large script or fragmented heap
    # keep the strips under the walking sprites. Leave headroom for the cast.
    while len(_base)<15 and gc.mem_free()>65000:
        try:
            _base.append(_asset(_backing+(14-len(_base))*5120,5120))
        except MemoryError:
            gc.collect()
            break
    _stage = number


def _mask(y, h):
    return ((1 << ((y+h+15)//16)) - (1 << (y//16))) & 32767


def _world(draw, view, motion, dirty):
    # Erase old bounds and composite every layer intersecting the changed
    # scanlines. This keeps foreground Pip intact while an NPC walks behind him.
    poses, offsets = motion['poses'], motion['offsets']
    for layer in _layers:
        actor, x, y, w, h, base, old, prev, image = layer
        x += offsets.get(actor, 0)
        if actor == 0:
            x, y = view[1]-22, view[2]-56
        frame = poses[actor]
        if (x, y) != old or prev != frame:
            if old:
                dirty |= _mask(old[1], h)
            dirty |= _mask(y, h)
            layer[6] = (x, y)
            if prev != frame:
                layer[7] = frame
                layer[8] = _texture(base+frame*w*h, w, h)
    focus = motion['focus']
    old_focus = _previous[1]['focus'] if _previous else []
    if focus != old_focus:
        for point in (focus,old_focus):
            if point:
                dirty |= _mask(point[1]-14,36)
    speech = motion['speech']
    before = _previous[1]['speech'] if _previous else []
    if speech != before:
        for caption in (before, speech):
            if caption:
                dirty |= _mask(caption[1], LINE_HEIGHT*len(caption[3]))
    for i in range(15):
        if not dirty & (1 << i):
            continue
        top = i*16
        if 14-i < len(_base):
            _buffer[:] = _base[14-i]
        else:
            _file.seek(_backing+5120*i)
            _file.readinto(_buffer)
        for layer in _layers:
            x, y = layer[6]
            if y < top+16 and y+layer[4] > top:
                _canvas.blit(layer[8], x, y-top, 227)
        if focus and focus[1]-14 < top+16 and focus[1]+22 > top:
            _canvas.blit(_texture(_index[34],36,36),focus[0]-14,focus[1]-14-top,227)
        if speech and speech[1] < top+16 and speech[1]+len(speech[3])*LINE_HEIGHT > top:
            _speech(speech, top)
        draw.image_bytearray(Vector(0, top), Vector(320, 16), _buffer)
    return dirty


def _icon(draw, n, x, y):
    draw.image_bytearray(Vector(x, y), Vector(32, 32), _asset(_index[15]+n*1024, 1024))


# Panels follow the 13 stage records in the asset table. Stream them through
# the existing scratch strip so the bag never requires a 40 KB allocation.
def _panel(draw, bag=False):
    height = 128 if bag else 80
    _file.seek(_index[31 if bag else 30])
    for y in range(320-height,320,16):
        _file.readinto(_buffer)
        draw.image_bytearray(Vector(0,y),Vector(320,16),_buffer)


def _rail(draw, view):
    # Repaint just the inlaid top rail as Pip passes each location.
    data = memoryview(_buffer)[:3200]
    data[:] = _rail_art
    rail = _canvas
    for x in view[9]:
        rail.blit(_marks[0],x-5,0,227)
    rail.blit(_marks[1],view[1]-5,0,227)
    draw.image_bytearray(Vector(0,240),Vector(320,10),data)


def _caption(draw, pos, line, ink, size=1):
    draw.text(pos,line,ink,size)
    if size:
        draw.text(Vector(pos.x+1,pos.y),line,ink,size)


def _grid(draw, view, bag):
    cursor = view[7]
    _panel(draw,True)
    _caption(draw,Vector(160-len(view[4])*4,203),view[4],0x8025,1)
    first = cursor//12*12
    for i in range(first, min(first+12, len(bag))):
        x, y = 29+i%6*45, 223+((i-first)//6)*37
        draw.fill_rectangle(Vector(x-2,y-2),Vector(36,36),0x8006 if i==cursor else 0xb326)
        _icon(draw,bag[i],x,y)
        if i==cursor:
            _caption(draw,Vector(x-10,y+9),'>',0x8006,1)
    _caption(draw,Vector(24,296),view[6][cursor],0x2804,1)
    _caption(draw,Vector(254,296),'%d/%d' % (cursor+1,len(bag)),0x8006,1)



def _speech(speech, top):
    x, y, c, lines = speech
    # Map transparent, outline and ink indices into the room's RGB332 palette.
    _palette.pixel(2, 0, ((c >> 16) & 224) | ((c >> 11) & 28) | ((c >> 6) & 3))
    for line in lines:
        if y < top+16 and y+LINE_HEIGHT > top:
            width = text_width(line)
            left = max(4, min(316-width, x-width//2))
            for char in line:
                i = ord(char)-32
                w = _ADVANCES[i]
                if i not in _letters:
                    _letters[i] = framebuf.FrameBuffer(glyph(i), w, LINE_HEIGHT, framebuf.GS8)
                _canvas.blit(_letters[i], left, y-top, 227, _palette)
                left += w
        y += LINE_HEIGHT


def _reward(draw, card, previous):
    n, caption, age = card
    # Open a gold frame from the middle out, then only move the sparkles.
    if not previous or previous[0] != n or previous[2] < 3:
        h = min(4,age+1)*38
        top = 110-h//2
        draw.fill_rectangle(Vector(53,top-3),Vector(214,h+6),0xfe87)
        _file.seek(_index[16]+31616*n+208*((152-h)//2))
        for row in range(0,h,8):
            count = min(8,h-row)
            draw.image_bytearray(Vector(56,top+row),Vector(208,count),_file.read(208*count))
        if age >= 3:
            draw.fill_rectangle(Vector(53,189),Vector(214,22),0x20a6)
            draw.text(Vector(160-len(caption)*4,194),caption,0xfe87,1)
    if age >= 3:
        for x in (53,264):
            draw.fill_rectangle(Vector(x,34),Vector(3,152),0xfe87)
            draw.fill_rectangle(Vector(x,34+(age*11+x)%144),Vector(3,7),0xffff)


def _paint(draw):
    global _previous
    view = _game.view()
    if view[0] != _stage:
        _scene(view[0])
    motion = _game.motion()
    bag, card = motion['bag'], motion['card']
    previous = _previous
    if card:
        _reward(draw, card, previous[1]['card'] if previous else [])
        if not previous or not previous[1]['card']:
            _hud(draw, view, motion)
    elif bag:
        if previous and previous[1]['bag'] and view == previous[0]:
            return
        # A quick I after a pickup can interrupt the floating icon or a
        # close-up. Restore those pixels before freezing the room behind the bag.
        if not previous or not previous[1]['bag']:
            dirty = 32767 if not previous or previous[1]['card'] else 0
            if previous and previous[1]['loot']:
                dirty |= _mask(4,44)
            _world(draw, view, motion, dirty)
        _grid(draw, view, bag)
    else:
        dirty = 32767 if not previous or previous[1]['card'] else 0
        if previous:
            before = previous[1]
            if before['bag']:
                dirty |= _mask(192,48)
            if before['loot'] != motion['loot']:
                dirty |= _mask(4,44)
        dirty = _world(draw, view, motion, dirty)
        hud = (not previous or view[4:] != previous[0][4:] or previous[1]['card']
               or motion['portrait'] != previous[1]['portrait'])
        moving = not hud and view[1] != previous[0][1]
        if not dirty and not hud and not moving:
            return
        if motion['loot']:
            for j, item in enumerate(motion['loot']):
                _icon(draw, item, 160-len(motion['loot'])*18+j*36, 10)
        # Crossing a hotspot changes one prompt, not the whole parchment.
        if (hud and previous and not previous[1]['card'] and not view[6] and not view[8]
                and view[4] == previous[0][4] and view[6:] == previous[0][6:]
                and motion['portrait'] == previous[1]['portrait']):
            draw.image_bytearray(Vector(80,272),Vector(240,16),_prompt_art)
            _prompt(draw,view[5])
            _rail(draw,view)
        elif hud:
            _hud(draw, view, motion)
        elif moving:
            _rail(draw,view)
    _previous = view, motion
    draw.swap()


def _prompt(draw,body):
    _caption(draw,Vector(82,272),body,0x2804,1 if len(body)<=27 else 0)


def _hud(draw, view, motion):
    scene, x, y, pose, head, body, rows, cursor, speaking, markers, title = view
    portrait = motion['portrait']
    _panel(draw)
    ink, wine = 0x2804, 0x8006
    left = 82 if portrait >= 0 else 18
    if portrait >= 0:
        draw.image_bytearray(Vector(13,252),Vector(60,60),_asset(_index[32]+3600*portrait,3600))
    _caption(draw,Vector(left,253),head,wine,1 if len(head)<29 else 0)
    if rows:
        first = max(0, min(len(rows)-3, cursor-1))
        draw.text(Vector(268,254),'%d/%d' % (cursor+1,len(rows)),wine)
        for j in range(first,min(first+3,len(rows))):
            top = 268+(j-first)*15
            if j==cursor:
                draw.fill_rectangle(Vector(16,top),Vector(286,15),wine)
            _caption(draw,Vector(20,top+1),('> ' if j==cursor else '  ')+rows[j],
                      0xffd5 if j==cursor else ink,1)
    elif motion['speech'] or scene==12:
        draw.fill_rectangle(Vector(82,274),Vector(204,1),0xb387)
        _caption(draw,Vector(82,282),'Enter   Skip spell' if scene==12 else 'Enter   Continue',ink,1)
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
        _rail(draw,view)
        _prompt(draw,body)
        draw.text(Vector(82,296),'I Bag  H Hint  M Look  Esc Journal',wine)



def start(vm):
    global _file, _game, _index, _stage, _canvas, _buffer, _held, _last, _tick
    if int(vm.draw.size.x) != 320 or int(vm.draw.size.y) != 320:
        return False
    stem = __file__.rsplit('.', 1)[0]
    _file = open(stem+'.dat', 'rb')
    _index = json.loads(_file.readline())
    _stage = _held = -1
    _last = _tick = ticks_ms()
    _buffer = bytearray(5120)
    _canvas = framebuf.FrameBuffer(_buffer, 320, 16, framebuf.GS8)
    global _letters, _palette, _marks, _down
    _down = False
    global _rail_art, _prompt_art
    _rail_art = _asset(_index[30],3200)
    # Only the right side is blank. Keep the portrait on the left intact.
    _prompt_art = bytearray(240*16)
    _file.seek(_index[30]+320*32)
    _file.readinto(_buffer)
    for row in range(16):
        _prompt_art[row*240:(row+1)*240] = _buffer[row*320+80:(row+1)*320]
    _marks = [framebuf.FrameBuffer(bytearray(_asset(_index[33]+110*i,110)),11,10,framebuf.GS8)
              for i in range(2)]
    _letters = {}
    _palette = framebuf.FrameBuffer(bytearray((227, 0, 255)), 3, 1, framebuf.GS8)
    _game = Game(_record, stem+'.sav')
    _paint(vm.draw)
    return True


# picocalc_keys.py supplies the pressed key until its matching release.
# Only a direction consumed in free play should survive an empty FIFO poll.
def run(vm, button=None):
    global _held, _last, _tick, _down
    key = vm.button if button is None else button
    if key == BUTTON_BACK:
        vm.back()
        return
    k = key if 0 <= key <= 4 else _keys.get(key, -1)
    now = ticks_ms()
    prior, _held = _held, k
    if k < 0 and _game.pose in (1, 2, 3, 7, 8, 9) and (button is not None or ticks_diff(now, _last) >= 140):
        k = IDLE
    if k == prior and (k >= OK or _game.menu or ticks_diff(now, _last) < 42):
        k = -1
    tick = ticks_diff(now, _tick) >= TICK_MS
    if tick:
        _game.key(TICK)
        _tick = now
    if k >= 0:
        _last = now
        _game.key(k)
    _down = 0 <= _held < 4 and not _game.pages and not _game.menu
    if tick or k >= 0:
        _paint(vm.draw)


def stop(vm):
    global _file, _game, _canvas, _buffer, _layers, _cache, _base, _previous
    global _letters, _palette, _marks
    global _rail_art, _prompt_art
    _rail_art = _prompt_art = _letters = _palette = _marks = None
    if _file:
        _file.close()
    _file = _game = _canvas = _buffer = _layers = _cache = _base = _previous = None
    gc.collect()
