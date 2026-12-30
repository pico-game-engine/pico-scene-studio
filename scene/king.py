"""Shared state machine for the desktop and SD versions of A Slightly Dead King."""
import gc
import json

# Picoware direction codes, then confirm, cancel, inventory, hint, save, load, idle.
UP, DOWN, RIGHT, LEFT, OK, CANCEL, BAG, HINT, SAVE, LOAD, IDLE = range(11)
TICK = 12
TICK_MS = 120
_CAST = ('King', 'King', 'Fumbleworth', 'Render', 'Nigel',
         'Bernard', 'Keith', 'Dog', 'Mortis', 'Lady')
_ITEMS = ('Wax', 'Queue_ticket', 'Sleeping_draught', 'Death_certificate', 'Coin',
          'Cloak', 'Gold_feather', 'Bottle', 'Sausage', 'Chilli_link', 'Lozenge',
          'Dragon_breath', 'Licence', 'Virgin_Tear', 'Invitation', 'Hand',
          'Warrant', 'Sword_and_stone', 'Empty_kit', 'Trousers', 'Restoration_kit',
          'Holiday_ticket')
_REWARDS = ('hand', 'permit', 'cert', 'licensed', 'breath', 'tear', 'rock',
            'crate', 'ready', 'human', 'bones', 'bird')
_CAPTIONS = ('A helping hand!', 'Warrant signed', 'Legally dead', 'Licence issued',
             'Sneeze bottled!', 'Virgin\'s Tear', 'Stone included', 'Crate unlocked',
             'Restoration kit ready', 'Long live the king!', 'Royal trousers!', 'All hail Keith!')
COLS = 6
SHOCK, ANGRY, WORRIED, HAPPY = range(1,5)
SPELL_FRAMES = 17
# Pip, Reginald and Fumbleworth, in the order of the 18 opening cues.
_OPENING = (
    (0,HAPPY,0), (0,HAPPY,0), (WORRIED,HAPPY,ANGRY), (HAPPY,HAPPY,0),
    (WORRIED,0,0), (WORRIED,HAPPY,HAPPY), (WORRIED,HAPPY,ANGRY),
    (SHOCK,SHOCK,SHOCK), (SHOCK,SHOCK,WORRIED), (WORRIED,SHOCK,ANGRY),
    (WORRIED,ANGRY,ANGRY), (SHOCK,ANGRY,ANGRY), (HAPPY,ANGRY,WORRIED),
    (ANGRY,ANGRY,WORRIED), (ANGRY,ANGRY,WORRIED), (WORRIED,ANGRY,0),
    (WORRIED,SHOCK,0), (SHOCK,WORRIED,0))
_REACTIONS = {
    'dog':{7:ANGRY,0:WORRIED}, 'permit':{7:HAPPY,0:HAPPY},
    'trousers':{7:WORRIED,0:SHOCK}, 'consent':{7:HAPPY,0:SHOCK},
    'cert':{14:HAPPY,7:SHOCK}, 'asleep':{7:HAPPY,0:WORRIED},
    'b3':{0:WORRIED}, 'b4':{0:ANGRY}, 'bow':{12:HAPPY,0:WORRIED},
    'heir':{12:HAPPY,0:SHOCK}, 'guard':{9:ANGRY}, 'sales':{9:HAPPY},
    'bought':{9:HAPPY,0:WORRIED}, 'admitted':{9:SHOCK,0:HAPPY},
    'exposed':{8:WORRIED,0:ANGRY}, 'sleep':{0:SHOCK}, 'sick':{11:WORRIED},
    'breath':{11:SHOCK,0:WORRIED}, 'waiting':{10:HAPPY,0:ANGRY},
    'licensed':{10:HAPPY,0:HAPPY}, 'rang':{10:SHOCK}, 'onion':{15:ANGRY},
    'invite':{15:HAPPY,0:SHOCK}, 'hand':{13:HAPPY,0:HAPPY},
    'pulled':{0:ANGRY}, 'rock':{0:SHOCK}, 'trial':{7:ANGRY,0:HAPPY},
    'bird':{12:HAPPY,0:HAPPY,7:SHOCK}, 'human':{7:SHOCK,0:WORRIED},
}
_COLORS = (0xffdf74, 0xffdf74, 0x94ffe6, 0xffb594, 0xe7beff,
           0xb9ff7f, 0xffffb3, 0xffc383, 0xffa4c4, 0x92eaff)


# Sprite lettering in printable ASCII order. Each byte describes a row from
# the top left, with bit 0 at the right edge. Two rows below the baseline
# leave room for descenders. Letter advances include a pixel of outline on
# either side, so neighboring sprites never overwrite one another.
_ROWS = (
    (0,), (1,1,1,1,1,0,1), (5,5,5), (10,10,31,10,31,10,10),
    (4,15,20,14,5,30,4), (25,25,2,4,8,19,19), (12,18,20,8,21,18,13), (1,1,1),
    (1,2,4,4,4,2,1), (4,2,1,1,1,2,4), (0,4,21,14,21,4), (0,4,4,31,4,4),
    (0,0,0,0,0,0,1,1,2), (0,0,0,15), (0,0,0,0,0,0,1), (1,1,2,4,8,16,16),
    # 0-9
    (14,17,19,21,25,17,14), (2,6,2,2,2,2,7), (14,17,1,6,8,16,31),
    (30,1,1,14,1,1,30), (2,6,10,18,31,2,2), (31,16,30,1,1,17,14),
    (6,8,16,30,17,17,14), (31,1,2,4,8,8,8), (14,17,17,14,17,17,14),
    (14,17,17,15,1,2,12),
    (0,0,1,0,0,0,1), (0,0,1,0,0,0,1,1,2), (0,1,2,4,2,1),
    (0,0,15,0,15), (0,4,2,1,2,4), (14,17,1,2,4,0,4), (14,17,23,21,23,16,14),
    # A-Z
    (14,17,17,31,17,17,17), (30,17,17,30,17,17,30), (15,16,16,16,16,16,15),
    (30,17,17,17,17,17,30), (15,8,8,14,8,8,15), (15,8,8,14,8,8,8),
    (15,16,16,23,17,17,15), (17,17,17,31,17,17,17), (7,2,2,2,2,2,7),
    (7,1,1,1,1,9,6), (17,18,20,24,20,18,17), (8,8,8,8,8,8,15),
    (17,27,21,21,17,17,17), (17,25,25,21,19,19,17), (14,17,17,17,17,17,14),
    (30,17,17,30,16,16,16), (14,17,17,17,21,18,13), (30,17,17,30,20,18,17),
    (15,16,16,14,1,1,30), (31,4,4,4,4,4,4), (17,17,17,17,17,17,14),
    (17,17,17,17,10,10,4), (17,17,17,21,21,21,10), (17,17,10,4,10,17,17),
    (17,17,10,4,4,4,4), (31,1,2,4,8,16,31),
    (7,4,4,4,4,4,7), (16,16,8,4,2,1,1), (7,1,1,1,1,1,7),
    (4,10,17), (0,0,0,0,0,0,15), (2,1),
    # a-z
    (0,0,14,1,15,9,15), (8,8,14,9,9,9,14), (0,0,7,8,8,8,7),
    (1,1,7,9,9,9,7), (0,0,6,9,15,8,7), (3,4,4,14,4,4,4),
    (0,0,7,9,9,9,7,1,14), (8,8,14,9,9,9,9), (1,0,1,1,1,1,1),
    (1,0,3,1,1,1,1,1,6), (8,8,9,10,12,10,9), (2,2,2,2,2,2,1),
    (0,0,26,21,21,21,21), (0,0,14,9,9,9,9), (0,0,6,9,9,9,6),
    (0,0,14,9,9,9,14,8,8), (0,0,7,9,9,9,7,1,1), (0,0,11,12,8,8,8),
    (0,0,7,8,6,1,14), (0,2,7,2,2,2,1), (0,0,9,9,9,9,7),
    (0,0,17,17,10,10,4), (0,0,17,17,21,21,10), (0,0,9,9,6,9,9),
    (0,0,9,9,9,9,7,1,14), (0,0,15,1,6,8,15),
    (3,4,4,8,4,4,3), (1,1,1,1,1,1,1), (12,2,2,1,2,2,12), (0,0,9,22),
)
LINE_HEIGHT = 20


def _advance(rows):
    bits = max(rows)
    width = 2 if bits else 6
    while bits:
        width += 2
        bits >>= 1
    return width


_FONT = {}
_ADVANCES = bytes([_advance(rows) for rows in _ROWS])


def configure_font(font):
    global _FONT, _ADVANCES
    _FONT = font
    glyphs = font.get('glyphs', {})
    spacing = font.get('spacing', 0)
    _ADVANCES = bytes([2 + spacing + 2*glyphs[c]['width'] if c in glyphs
                       else spacing + _advance(_ROWS[ord(c)-32])
                       for c in (chr(i) for i in range(32, 127))])


def glyph(index):
    # Identical indices and metrics for the designer, Play and framebuf.
    w = _ADVANCES[index]
    pixels = bytearray(w*LINE_HEIGHT)
    rows = _FONT.get('glyphs', {}).get(chr(index+32), {}).get('rows', _ROWS[index])
    weight = _FONT.get('weight', 2)
    shift = _FONT.get('baseline', 7) - 7
    style = _FONT.get('style', 'outline')
    for ink in (1, 2):
        if ink == 1 and style == 'plain':
            continue
        pad = 1 if ink == 2 else 2 if style == 'shadow' else 0
        size = weight + (2 if pad == 0 else 0)
        for y, row in enumerate(rows):
            x = w-4-_FONT.get('spacing', 0)
            while row:
                if row & 1:
                    for i in range(size):
                        line = 2*y+shift+pad+i
                        if 0 <= line < LINE_HEIGHT:
                            for j in range(size):
                                pixels[line*w+x+pad+j] = ink
                row >>= 1
                x -= 2
    return pixels


def text_width(words):
    return sum(_ADVANCES[ord(c)-32] for c in words)


def dialogue_lines(words):
    # Keep short exchanges near the speaker. Leave more horizontal room
    # for long passages so the stack stays clear of the cast.
    limit = 268 if text_width(words) <= 510 else 308
    lines = []
    line = ''
    for word in words.split():
        trial = line + ' ' + word if line else word
        if text_width(trial) <= limit:
            line = trial
            continue
        if line:
            lines.append(line)
        line = ''
        width = 0
        for c in word:
            step = _ADVANCES[ord(c)-32]
            if width + step > limit:
                lines.append(line)
                line, width = '', 0
            line += c
            width += step
    if line:
        lines.append(line)
    # Move a trailing word down only if it reduces the wider line.
    for i in range(len(lines)-1, 0, -1):
        while ' ' in lines[i-1]:
            first, last = lines[i-1].rsplit(' ', 1)
            lower = last + ' ' + lines[i]
            if text_width(lower) >= text_width(lines[i-1]):
                break
            lines[i-1], lines[i] = first, lower
    return lines


def head_top(actor, feet):
    return feet - (38 if actor in (12,13) else 86 if actor==11 else 70) - 9


def label(token):
    return token.replace('_', ' ')


class Game:
    def __init__(self, read, slot, info=None, room=None):
        self.info = info or {}
        configure_font(self.info.get('lettering', {}))
        self.story = self.info.get('story', {})
        self.royal = self.info.get('king', True) or self.story.get('classic', False)
        self.blank = self.info.get('blank', False)
        self.inventory = self.info.get('items', ()) if self.blank else _ITEMS
        self.player = 'Player' if self.blank else 'Pip'
        self.cast = tuple('Character '+str(i+1) for i in range(10)) if self.blank else _CAST
        self.completed = False
        self.last_words, self.lines = None, []
        self.examined = set()
        self.history = []
        self.page_number = 0
        self.page = {}
        self.styles = ()
        self.branch = None
        self.read = read
        self.slot = slot
        self.title = room is None and (not self.blank or bool(self.story))
        self.mode = ""
        self.flags = []
        self.pending = []
        self.pages = []
        self.menu = []
        self.cursor = 0
        self.hint = ''
        self.intro = 0
        self.clock = self.age = 0
        self.pickup = self.reward = self.traveler = -1
        self.elapsed = 0
        self.loot = []
        if room is None:
            self.move(self.info.get('start', 0), 100 if not self.blank else 42)
        else:
            self.move(room)
        if self.title:
            self.choose(self.info.get('title', 'A Slightly Dead King'), ['New game', 'Continue', 'Controls'], 'title')

    def move(self, room, x=42):
        # Read the destination before retiring the current room and its cues.
        if room < 0 or ('ids' in self.info and room not in self.info['ids']):
            raise ValueError("Missing adventure room")
        gc.collect()
        place = self.read(room if room < 8 else room+5)
        if not isinstance(place, dict) or not isinstance(place.get('cast'), list):
            raise ValueError("Invalid adventure room")
        self.branch = None
        self.film = self.reward_film = None
        self.shot = {}
        self.room = room
        self.x, self.y = x, 215
        self.pose = self.step = 0
        self.place = place
        self.path, self.transfer = [], None
        if self.blank:
            self.cast = ['Character '+str(i+1) for i in range(10)]
            for actor in self.place['cast']:
                if len(actor) > 3:
                    self.cast[actor[0]-6] = actor[3]
            # A speaker can always be addressed explicitly by slot.
            for actor in self.place['cast']:
                i = actor[0]-6
                if self.cast.count(self.cast[i]) > 1:
                    name = self.cast[i]
                    for j in range(len(self.cast)):
                        if self.cast[j] == name:
                            self.cast[j] = name+' #'+str(j+1)
        self.walk = self.place.get('walk', (191, 234, x, 215))
        self.x, self.y = self.walk[2], self.walk[3]
        self.look_cursor = 0
        self.positions, self.facing, self.hidden = {}, {}, []
        self.queue = self.active = None
        self.walking = False
        self.bind_motion()

    def bind_motion(self):
        # Resolve names once per room, outside the render loop. The editor
        # and a packaged game both keep the original marker records.
        self.director = self.place.get('motion', {})
        self.profiles = {}
        self.clips = {}
        for key, profile in self.director.get('actors', {}).items():
            actor = int(key)
            self.profiles[actor] = profile
            for row in self.place.get('poseMarks', ()):
                if row[0] != actor:
                    continue
                clips = {}
                for state, name in profile.get('states', {}).items():
                    frames = [i for i, marker in enumerate(row[5]) if marker.get('clip') == name]
                    if frames:
                        clips[state] = frames
                self.clips[actor] = clips

    def has(self, conditions):
        for c in conditions.split():
            if c.startswith('!'):
                if c[1:] in self.flags:
                    return False
            elif c not in self.flags:
                return False
        return True

    def items(self):
        return [v for v in self.flags if 'A' <= v[0] <= 'Z']

    def target(self):
        best, distance = None, 25
        for spot in self.place['spots']:
            if spot.get('hide') in self.flags or spot.get('actor') in self.hidden:
                continue
            d = abs(self.x - spot['x'])
            if d < distance:
                best, distance = spot, d
        return best

    def present(self, index):
        self.page_number = index
        self.page = self.styles[index] if index < len(self.styles) else {}
        if self.pages:
            speaker, words = self.line()
            self.history.append([self.room, self.page.get('speaker', -1), speaker, words, self.page.get('key', '')])
            if len(self.history) > 32:
                self.history.pop(0)

    def line(self):
        actor = self.page.get('speaker')
        if actor is not None:
            return (self.player if not actor else self.cast[actor-6]), self.pages[0]
        parts = self.pages[0].split(': ', 1)
        return (parts[0], parts[1]) if len(parts) == 2 else (self.player, parts[0])

    def talk(self, speech, effect='', styles=()):
        self.age = 0
        self.menu = []
        self.pending = effect.split()
        self.pages = speech.split('|') if speech else []
        self.styles = styles
        self.present(0)
        if not self.pages:
            self.finish()
            self.start_reward()

    def finish(self):
        for v in self.pending:
            if v.startswith('@'):
                self.move(int(v[1:]))
            elif v.startswith('-'):
                if v[1:] in self.flags:
                    self.flags.remove(v[1:])
            elif v not in self.flags:
                self.flags.append(v)
                if v in self.inventory:
                    self.pickup = 0
                    if not self.blank:
                        self.loot.append(_ITEMS.index(v))
                if not self.blank and v in _REWARDS:
                    self.reward = _REWARDS.index(v)
                if self.royal and v == 'feast':
                    self.traveler = 7
        self.pending = []

    def choose(self, head, options, mode):
        self.head, self.menu, self.mode, self.cursor = head, options, mode, 0

    def seen_key(self, meta):
        return 'seen_' + str(self.room) + '_' + meta['id']

    def available(self, spot, parent=None, item=None):
        choices, fallback = [], []
        for r in spot['rules']:
            meta = r[4] if len(r) > 4 else {}
            if meta.get('parent') != parent or meta.get('pair'):
                continue
            if (r[0] != '*'+item if item else r[0].startswith('*')):
                continue
            if not self.has(r[1]) or (meta.get('once') and self.seen_key(meta) in self.flags):
                continue
            if meta.get('recipient') in self.hidden:
                continue
            (fallback if meta.get('fallback') else choices).append(r)
        return choices or fallback

    def offer_replies(self):
        if not self.branch:
            return
        spot, parent = self.branch
        self.branch = None
        self.actions = self.available(spot, parent)
        if self.actions:
            self.choose(spot['name'], [r[0] for r in self.actions]+['Leave'], 'reply')

    def options(self):
        spot = self.target()
        if not spot:
            self.map()
            return
        self.actions = self.available(spot)
        if len(spot['rules']) == 1 and self.actions and self.actions[0][2].startswith('@'):
            self.apply(self.actions[0])
            return
        labels = [r[0] for r in self.actions]
        if self.items():
            labels.append('Use item...')
        self.choose(spot['name'], labels + ['Look around', 'Leave'], 'actions')

    def map(self):
        # Scenery has no use-distance or rule effects. Existing walk targets
        # keep their directions, even where art and walkable floor differ.
        if self.blank and not self.place['look']:
            return
        self.choose('Look around', [row[2] for row in self.place['look']] + ['Leave'], 'map')
        self.cursor = self.look_cursor

    def look_heading(self):
        if self.cursor < len(self.menu)-1:
            for spot in self.place['spots']:
                if spot['name'] == self.menu[self.cursor]:
                    if spot == self.target():
                        return 'Look / within reach'
                    return 'Look / walk ' + ('left' if self.x > spot['x'] else 'right')
        return 'Look around'

    def inspect(self):
        self.look_cursor = self.cursor
        row = self.place['look'][self.cursor]
        key = 'look_' + str(self.room) + '_' + str(self.cursor)
        again = len(row)>4 and (key in self.flags or key in self.examined)
        if len(row)>4:
            if self.blank and not again:
                self.flags.append(key)
            else:
                self.examined.add(key)
        self.mode = 'observing'
        self.talk(row[4 if again else 3])

    def bag(self):
        spot = self.target()
        if not self.items():
            self.talk("Inventory is empty." if self.blank else "Pip: Two pockets. One hole. No possessions.")
            return
        self.choose('Use on ' + spot['name'] if spot else 'Inventory',
                    [label(i) for i in self.items()] + ['Leave'], 'bag')

    # Cinematics are presentation only. The rule commits once, before a
    # reward starts. Sampling, cancelling or looping never invokes its effects.
    def begin_film(self, name=None):
        for film in self.place.get('cinematics', ()):
            if (film.get('opening') if name is None else film['id'] == name):
                self.film = film
                self.sample_film(0)
                return

    def film_line(self, cue):
        actor = cue['actor']
        name = self.cast[actor-6] if actor else self.player
        self.history.append([self.room, actor, name, cue['value'], ''])
        if len(self.history) > 32:
            self.history.pop(0)

    def stop_film(self, skipped=False):
        if skipped:
            # Leave the same transcript even if the player skips the effect.
            ms = self.shot['tick'] * TICK_MS
            lines = [cue for cue in self.film['cues'] if cue['track'] == 'dialogue' and cue['at'] > ms]
            for cue in sorted(lines, key=lambda c: c['at']):
                self.film_line(cue)
        reward = not self.film.get('opening')
        self.film = None
        self.shot = {}
        if reward:
            self.pickup = self.reward = -1
            self.loot = []
            self.offer_replies()

    def film_position(self, actor):
        if self.intro == 8 and actor:
            return (160,169) if actor==7 else (246,184)
        return self.position(actor)

    def sample_film(self, tick):
        film = self.film
        ms = tick*TICK_MS
        if ms >= film['duration']:
            self.stop_film()
            if self.intro == 8:
                self.age = SPELL_FRAMES
            return
        shot = {'id': film['id'], 'tick': tick}
        for cue in film['cues']:
            kind, value = cue['track'], cue['value']
            start = cue['at']
            t = (ms-start)//TICK_MS
            if kind == 'event' and value == 'swap':
                # Retiming the key stretches the approach and release
                # independently. The ninth baked frame is the impact pose.
                if ms < start:
                    shot['swap'] = ms*9//start
                else:
                    shot['swap'] = 9+(ms-start)*8//(film['duration']-start)
            if t < 0 or ms >= start+cue['length']:
                continue
            if kind == 'camera':
                shot['dx'] = (3,-2,2,-1)[t%4]
            elif kind == 'effect':
                if value == 'flash':
                    shot['flash'] = True
                else:
                    actor = cue['actor']
                    x,y = self.film_position(actor)
                    # Integer radial paths with gravity and a short tail.
                    stars = []
                    for i,(u,v) in enumerate(((5,0),(4,-4),(0,-5),(-4,-4),(-5,0),(-4,4),(0,5),(4,4))):
                        a = (t + i%2)%10
                        stars.append([x+u*(a+2), y-32+v*(a+2)+a*a//3, 3-a//4])
                    shot['stars'] = stars
            elif kind == 'actor':
                shot['actor'] = [cue['actor'], (0,-5,-9,-11,-11,-9,-5,0)[t%8]]
            elif kind in ('animation','expression','dialogue'):
                shot[kind] = [cue['actor'],value,t]
                if kind == 'dialogue' and not t:
                    self.film_line(cue)
            elif not t:
                shot[kind] = value
        self.shot = shot
        self.heard = False

    def start_reward(self):
        name = self.reward_film
        self.reward_film = None
        if name and not self.menu and not self.completed and not self.pages:
            self.begin_film(name)
        if not self.film:
            self.offer_replies()

    def apply(self, rule):
        self.actions = []
        meta = rule[4] if len(rule) > 4 else {}
        self.reward_film = meta.get("cinematic")
        effect = rule[2]
        speech = rule[3] or ('The End' if 'end' in effect.split() else '')
        styles = meta.get('pages', ())
        if meta:
            if meta.get('once') or meta.get('repeat'):
                key = self.seen_key(meta)
                if key in self.flags and meta.get('repeat'):
                    speech = meta['repeat']
                    styles = [styles[0].copy()]
                    styles[0]['key'] = meta['id']+'.repeat'
                effect = key + ' ' + effect
            if meta.get('pair'):
                effect = '-'+rule[0][1:]+' -'+meta['pair']+' '+meta['result']+' '+effect
            elif meta.get('recipient'):
                effect = '-'+rule[0][1:]+' '+effect
            spot = self.target()
            if spot and not rule[0].startswith('*'):
                self.branch = (spot, meta['id'])
        use = rule[0].startswith('*') and 'use' in self.clips.get(0, {})
        if '~' not in effect and not use:
            self.talk(speech, effect, styles)
            return
        self.styles = styles
        self.page = {}
        self.menu, self.pending, self.pages = [], [], []
        # Timed cues run in three phases. A page stays up until its cues
        # finish AND the player accepts it. Effects retain their graph order.
        before, during, after = [], {}, []
        for word in effect.split():
            if word.startswith('~'):
                actor, state, route, when, ticks = word[1:].split(':')
                cue = (int(actor), state, route, int(ticks))
                if when == 'before':
                    before.append(cue)
                elif when == 'after':
                    after.append(cue)
                else:
                    during.setdefault(int(when), []).append(cue)
            else:
                after.append(word)
        if use and '~0:use:' not in rule[2]:
            before.append((0, 'use', '0', 4))
        self.queue = before
        if speech:
            for i, line in enumerate(speech.split('|')):
                self.queue.append([line, i])
                self.queue.extend(during.get(i+1, ()))
                self.queue.append(None)
        self.queue.extend(after)
        # An explicit player pickup times a single Give, even when the reach
        # happens before speech. A plain Give keeps the default pickup.
        self.transfer = None
        if '~0:pickup:' in rule[2]:
            for step in after:
                if isinstance(step, str) and step in self.inventory:
                    self.transfer = step
                    self.queue.remove(step)
                    break
        self.advance()

    def profile(self, actor):
        return self.profiles.get(actor, {})

    def floor(self, x, y):
        if not 22 <= x <= 298:
            return False
        if self.walk[0] <= y <= self.walk[1]:
            return True
        for l, t, r, b in self.director.get('areas', ()):
            if l <= x <= r and t <= y <= b:
                return True
        return False

    def position(self, actor):
        if not actor:
            return self.x, self.y
        if actor in self.positions:
            return self.positions[actor]
        for row in self.place['cast']:
            if row[0] == actor:
                return row[1], row[2]

    def advance(self):
        self.active = None
        self.walking = False
        self.pose = 6 if self.facing.get(0) == 'left' else 0
        while self.queue:
            step = self.queue.pop(0)
            if step is None:
                return
            if isinstance(step, list):
                self.pages, self.age = [step[0]], 0
                self.present(step[1])
            elif isinstance(step, tuple):
                actor, state, route, ticks = step
                self.active, self.beat = step, 0
                x, y = self.position(actor)
                self.path = []
                if state == 'walk':
                    self.path = list(self.director['routes'][route]['points'])
                elif state in ('entrance', 'exit'):
                    facing = self.profile(actor).get('facing', 'auto')
                    left = x < 160 if facing == 'auto' else facing == 'left'
                    if state == 'entrance':
                        for row in self.place['cast']:
                            if row[0] == actor:
                                x, y = row[1], row[2]
                        if facing != 'auto':
                            left = not left
                        self.positions[actor] = (-64 if left else 384, y)
                        self.path = [(x, y)]
                    else:
                        self.path = [(-64 if left else 384, y)]
                if actor in self.hidden and self.path:
                    self.hidden.remove(actor)
                if self.path:
                    self.turn(actor, self.path[0][0]-self.position(actor)[0])
                return
            else:
                self.pending = [step]
                if step.startswith('@'):
                    self.loot = []
                elif step in self.inventory or step in _REWARDS:
                    self.elapsed = 0
                self.finish()
                if self.pickup == 0:
                    self.active = (0, 'pickup', '0', 7)
                    self.beat, self.path = 0, []
                    return
        self.queue = None
        self.after_dialogue()

    def turn(self, actor, dx):
        if dx:
            self.facing[actor] = 'left' if dx < 0 else 'right'

    def tick_cue(self):
        actor, state, route, duration = self.active
        self.beat += 1
        if not self.path:
            if self.beat >= duration:
                if actor == 0 and state == 'pickup' and self.transfer:
                    self.pending = [self.transfer]
                    self.elapsed = 0
                    self.transfer = None
                    self.finish()
                    self.pickup = -1
                self.advance()
            return
        x, y = self.position(actor)
        tx, ty = self.path[0]
        dx, dy = tx-x, ty-y
        self.turn(actor, dx)
        distance = max(abs(dx), abs(dy), 1)
        speed = min(distance, self.profile(actor).get('speed', 5))
        if actor:
            self.positions[actor] = x+dx*speed//distance, y+dy*speed//distance
        else:
            for i in range(1, speed+1):
                u, v = x+dx*i//distance, y+dy*i//distance
                if not self.floor(u, v):
                    self.active = self.queue = self.transfer = None
                    self.path, self.walking = [], False
                    self.branch = self.reward_film = None
                    self.talk(self.player + ": I can't get there.")
                    return
                self.x, self.y = u, v
        if speed == distance:
            self.path.pop(0)
            if not self.path:
                if state == 'exit' and actor not in self.hidden:
                    self.hidden.append(actor)
                self.advance()

    def recipes(self):
        for spot in self.place['spots']:
            for r in spot['rules']:
                if len(r)>4 and r[4].get('pair'):
                    yield r

    def select_item(self, item):
        if len(self.items())>1 and any(True for r in self.recipes()):
            self.first_item = item
            self.partners = [i for i in self.items() if i != item]
            spot = self.target()
            self.choose(label(item), ['Use on '+spot['name'] if spot else 'Use here']+
                        ['Combine with '+label(i) for i in self.partners]+['Leave'], 'combine')
        else:
            self.use(item)

    def combine(self, a, b):
        fallback = None
        for r in self.recipes():
            first, second = r[0][1:], r[4]['pair']
            if (a == first and b == second) or (a == second and b == first):
                if not self.has(r[1]) or (r[4].get('once') and self.seen_key(r[4]) in self.flags):
                    continue
                if r[4].get('fallback'):
                    fallback = r
                elif r[4]['result'] not in self.flags:
                    self.apply(r)
                    return
        if fallback:
            self.apply(fallback)
        else:
            self.talk("Those don't fit together.")

    def use(self, item):
        spot = self.target()
        if spot:
            rules = self.available(spot, item=item)
            if rules:
                self.apply(rules[0])
                return
        if self.blank:
            self.talk('Cannot use '+label(item)+' here.')
            return
        if item == 'Cloak':
            line = "I'm wearing it. Can you tell? Neither can I."
        elif item == 'Sword_and_stone':
            line = "I'm saving what's left of my spine for the rope."
        elif item == 'Sausage':
            line = "The dog would never forgive me."
        elif item == 'Hand':
            line = "I promised to return it in signing condition."
        elif item == 'Holiday_ticket':
            line = "Perhaps I should wave this at the mirror."
        elif not spot:
            line = label(item) + ". I'll walk up to something before using it."
        else:
            line = label(item) + "? On " + spot['name'] + "? I'm supervised, you know."
        self.talk('Pip: ' + line)

    def clue(self):
        if not self.royal and not self.story:
            self.talk('M to look around. I for inventory.' if self.blank else 'Pip: M lets me look around. I opens my pockets.')
            return
        for cond, first, second in self.read(9):
            if self.has(cond):
                self.talk("Hint: " + (second if self.hint == first else first))
                self.hint = first
                return
        self.talk("No hint available yet.")

    def checkpoint(self, load):
        global _read_save, _write_save
        try:
            if not self.slot:
                raise ValueError()
            # Packaged players embed these helpers. Import only in standalone Python.
            if "_write_save" not in globals():
                from save_slot import _read_save, _write_save
            if load:
                version, room, x, y, flags = _read_save(self.slot)
                if (version != 'king1' or type(room) != int or room not in self.info.get('ids', range(8))
                    or type(x) != int or not 22 <= x <= 298 or type(y) != int or not 56 <= y <= 234
                    or type(flags) != list or not all(type(v) == str and v for v in flags)):
                    raise ValueError()
                self.move(room, x)
                self.x = x
                if not self.floor(x, y):
                    y = min(self.walk[1], max(self.walk[0], y))
                # Earlier saves allowed showing the ticket before calling the mirror.
                if 'exposed' in flags and 'called' not in flags:
                    flags.append('called')
                self.y, self.flags, self.title = y, flags, False
                self.menu, self.pages, self.pending, self.loot = [], [], [], []
                self.pickup = self.reward = self.traveler = -1
                self.completed = False
            else:
                _write_save(self.slot, ['king1', self.room, self.x, self.y, self.flags])
                self.talk("Progress saved." if self.blank else "Pip: Progress saved. Even the embarrassing bits.")
        except (OSError, ValueError, TypeError, IndexError, KeyError):
            self.talk(self.player + (": No usable save." if load else ": I couldn't write the save."))

    def select(self):
        n = self.cursor
        mode = self.mode
        last = n == len(self.menu)-1
        self.menu = []
        if mode == 'title':
            if n == 0:
                self.title = False
                if self.royal or self.story:
                    self.intro = 1 if self.royal else 0
                    self.talk(self.read(8))
                else:
                    self.move(self.info.get('start', 0))
            elif n == 1:
                self.checkpoint(True)
            else:
                self.talk("Arrows move. Enter interacts. I opens inventory. M looks around. H gives hints. S saves. L loads." if self.blank else
                          "Pip: Walk with the arrows. Enter interacts. Up and Down choose. Esc backs out.|Pip: I opens the bag. H hints twice. S saves. L loads. M lets me look around.|Pip: The guests won't arrive until we're ready. Take your time.")
        elif last:
            return
        elif mode == 'actions':
            if n == len(self.actions) + bool(self.items()):
                self.map()
            elif n == len(self.actions):
                self.bag()
            else:
                self.apply(self.actions[n])
        elif mode == 'map':
            self.inspect()
        elif mode == 'bag':
            self.select_item(self.items()[n])
        elif mode == 'combine':
            if n:
                self.combine(self.first_item, self.partners[n-1])
            else:
                self.use(self.first_item)
        elif mode == 'reply':
            self.apply(self.actions[n])
        elif mode == 'confirm':
            self.checkpoint(self.loading)
        elif mode == 'journal':
            if n == 5:
                self.choose('History', [h[2]+': '+h[3] for h in self.history[::-1]]+['Leave'], 'history')
            else:
                self.key((BAG, HINT, 11, SAVE, LOAD)[n])
        elif mode == 'history':
            line = self.history[-1-n]
            self.pending = []
            self.pages = [line[2]+': '+line[3]]
            self.page, self.styles, self.page_number = {}, (), 0

    def after_dialogue(self):
        if not self.title and 'end' not in self.flags:
            self.start_reward()
        if self.title:
            self.__init__(self.read, self.slot, self.info)
        elif 'end' in self.flags:
            self.flags.remove('end')
            if self.info.get('flow'):
                self.completed = True
                return
            self.title = True
            if self.story:
                first, second = self.story.get('first'), self.story.get('second')
                route = 10 if first and self.has(first) else 11 if second and self.has(second) else 12
                ending = self.read(route)
                if self.story.get('bonus') and self.has(self.story.get('bonusIf', '')):
                    ending += '|' + self.story['bonus']
                if self.story.get('credits'):
                    ending += '|' + self.story['credits']
                self.talk(ending)
                return
            if not self.royal:
                self.__init__(self.read, self.slot, self.info)
                return
            self.talk(self.read(10 if 'human' in self.flags else 11 if 'bones' in self.flags else 12)
                      + ('|Pip: The wizard now answers complaints. The echo down there is wonderful.' if 'trial' in self.flags else '')
                      + '|The End: A Slightly Dead King. No monarchs were permanently inconvenienced.')

    def key(self, k):
        if k == TICK:
            self.clock = (self.clock + 1) % 65520
            self.age = min(60, self.age+1)
            if self.pickup >= 0:
                self.pickup = self.pickup+1 if self.pickup < 6 else -1
            self.elapsed = min(60, self.elapsed+1)
            if self.film:
                self.sample_film(self.shot['tick']+1)
            if self.active:
                self.tick_cue()
            return
        if self.queue is not None:
            if not self.active and self.pages and k == OK:
                self.pages = []
                self.page = {}
                self.advance()
            return
        self.walking = False
        if k == IDLE:
            self.pose = 6 if self.pose in (7, 8, 9) else 0 if self.pose in (1, 2, 3) else self.pose
            return
        if self.film:
            if self.intro == 8 and k not in (OK, CANCEL):
                return
            self.stop_film(True)
            if self.menu or (self.intro != 8 and k in (OK, CANCEL)):
                return
        self.pickup = self.reward = self.traveler = -1
        self.elapsed = 0
        self.loot = []
        if self.pages:
            if k == CANCEL and (self.intro or self.mode=='observing'):
                self.pages = []
            elif k == OK:
                self.pages.pop(0)
                self.age = 0
            else:
                return
            self.present(self.page_number+1)
            if self.pages:
                if self.intro:
                    self.intro += 1
                    if self.intro == 8:
                        self.begin_film()
                    if self.intro in (15, 18):
                        self.traveler = 8 if self.intro == 15 else 13
                return
            self.intro = 0
            if self.mode == 'observing':
                self.map()
                return
            self.finish()
            self.after_dialogue()
            return
        if self.menu:
            if k in (UP, LEFT, RIGHT, DOWN):
                n = len(self.menu)
                if self.mode == 'bag' and k in (UP, DOWN) and n > COLS:
                    rows = (n+COLS-1)//COLS
                    row = (self.cursor//COLS + (-1 if k == UP else 1)) % rows
                    self.cursor = min(n-1, row*COLS + self.cursor%COLS)
                else:
                    self.cursor = (self.cursor + (-1 if k in (UP, LEFT) else 1)) % n
            elif k == OK:
                self.select()
            elif (k == CANCEL or (k == 11 and self.mode=='map')) and not self.title:
                self.menu = []
            return
        if k < 4:
            self.step = (self.step + 1) % 8
            speed = self.profile(0).get('speed', 5 if k >= 2 else 4)
            dx, dy = (0, 0, 1, -1)[k], (-1, 1, 0, 0)[k]
            self.turn(0, dx)
            for i in range(speed):
                if not self.floor(self.x+dx, self.y+dy):
                    break
                self.walking = True
                self.x, self.y = self.x+dx, self.y+dy
            self.pose = (5, 4, 1, 7)[k] + ((0, 1, 2, 1)[self.step//2] if k >= 2 else 0)
        elif k == OK:
            self.options()
        elif k == BAG:
            self.bag()
        elif k == HINT:
            self.clue()
        elif k == 11:
            self.map()
        elif k in (LOAD, SAVE):
            self.loading = k == LOAD
            self.choose('Save and load' if self.blank else 'Royal archives', ['Load saved game?' if self.loading else 'Save over slot 1?', 'Cancel'], 'confirm')
            self.cursor = 1
        elif k == CANCEL:
            self.choose('Journal', ['Inventory', 'Hint', 'Look around', 'Save', 'Load', 'History', 'Leave'], 'journal')

    def speech(self, offsets, rise=None):
        if not self.pages or (self.title and self.room == 0):
            return []
        view = self.view()
        stage, name, words = view[0], view[4], view[5]
        actors = self.place['cast']
        if stage in (8, 9):
            actors = ((6 if stage == 8 else 7,160,169), (8,246,184))
        slot = self.page.get("speaker")
        if slot == 0 or (slot is None and name == self.player):
            x, bottom, color = self.x, self.y-61, 0xffffff
        else:
            for placement in actors:
                actor, x, feet = placement[:3]
                if (actor == slot if slot is not None else self.cast[actor-6] == name) and actor not in self.hidden:
                    x += offsets.get(actor, 0)
                    bottom = head_top(actor, feet + (rise.get(actor, 0) if rise else 0))
                    color = _COLORS[actor-6]
                    break
            else:
                return []
        if words != self.last_words:
            self.lines = dialogue_lines(words)
            self.last_words = words
            self.line_width = max([text_width(line) for line in self.lines] or [0])
        left = max(4, min(316-self.line_width, x-self.line_width//2))
        for placement in actors:
            actor, center, feet = placement[:3]
            if actor in self.hidden:
                continue
            center += offsets.get(actor, 0)
            feet += rise.get(actor, 0) if rise else 0
            if left-22 <= center <= left+self.line_width+22:
                bottom = min(bottom, head_top(actor, feet))
        pos = self.page.get('position')
        if pos in ('top', 'bottom'):
            x = 160
            bottom = 236 if pos == 'bottom' else 4
        if 'color' in self.page:
            color = int(self.page['color'][1:], 16)
        return [x, max(4, bottom-LINE_HEIGHT*len(self.lines)), color, self.lines]

    def reactions(self, name):
        # Cues and rule outcomes survive dialogue rewrites. The listeners
        # can react to what the speaker just did, even in a silent pause.
        if self.blank:
            return {}
        if self.intro:
            moods = _OPENING[self.intro-1]
            if self.story.get('faces'):
                names = ('neutral', 'shock', 'angry', 'worried', 'happy')
                moods = [moods[i] if v == 'auto' else names.index(v)
                         for i, v in enumerate(self.story['faces'][self.intro-1])]
            return {0:moods[0], 6:moods[1], 7:moods[1], 8:moods[2]}
        if not self.pages:
            return {0:HAPPY} if self.loot or self.reward >= 0 else {}
        if 'human' in self.pending and len(self.pages)<=5:
            return {6:WORRIED if len(self.pages)==3 else HAPPY, 0:HAPPY}
        if self.mode=='observing':
            if name=='Pip' and '!' in self.pages[0]:
                return {0:SHOCK}
            if name=='Pip' and '?' in self.pages[0]:
                return {0:WORRIED}
        if self.title and self.room == 7:
            return {0:HAPPY, 6:HAPPY, 7:HAPPY, 12:HAPPY}
        for event in self.pending:
            if event in _REACTIONS:
                return _REACTIONS[event]
            if event in _REWARDS:
                return {0:HAPPY, 7:HAPPY}
        if name == 'Pip' and '?' in self.pages[0]:
            return {0:WORRIED}
        return {}



    def motion(self, render_only=False):
        # Pose 0 is Pip, 1 is the room, 6..15 match the cast art numbers.
        # Never advance story state, consume a key or delay movement for a pose.
        t, age = self.clock, self.age
        speaker = name = ''
        shot = self.shot
        spell = self.intro == 8 and (bool(shot) or age < SPELL_FRAMES)
        slot = self.page.get('speaker') if self.pages else None
        expression = self.page.get('expression', 'auto') if self.pages else 'auto'
        if self.pages and not spell:
            name, words = self.line()
            if age < min(32, 4+len(words)//3) and words.strip('. '):
                speaker = name
        moods = self.reactions(name)
        if slot is not None and expression != 'auto':
            moods[slot] = ('neutral','shock','angry','worried','happy').index(expression)
        if spell:
            moods[8] = ANGRY if age < 5 else SHOCK
        pip = self.pose
        mirror = 8 if pip in (6, 7, 8, 9) else 0
        if self.pickup >= 0:
            pip = 10 + mirror + (0, 1, 1, 2, 2, 3, 3)[self.pickup]
        elif moods.get(0) and (self.pages or self.pose in (0,6)):
            pip = 30 + mirror + 2*(moods[0]-1) + int(speaker==self.player and age%3!=1)
        elif speaker == self.player:
            pip = 10 + mirror + (4, 5, 6, 5, 6, 5, 4, 7, 4, 5)[age % 10]
        elif pip in (0, 4, 5, 6):
            if t % 37 == 23 and pip in (0, 6):
                pip = 17 + mirror
            elif t % 18 in (5, 6, 7, 8, 9, 10):
                pip = 26 + (0, 4, 5, 6).index(pip)
        poses = [pip, t % 8, age if spell else 0, 0, 0, 0]
        for i in range(len(_CAST)):
            beat = (t + 7*i) % (14 + i % 5 * 2)
            frame = 2 if beat == 0 else int(3 <= beat <= 9)
            if speaker == self.cast[i] and (slot is None or slot == 6+i):
                frame = (3, 0, 4, 1, 3, 4, 0, 3, 1)[age % 9]
            actor = 6+i
            mood = moods.get(actor)
            if mood:
                # The reaction pairs follow idle, talking and any walk cycle.
                walks = 8 if actor==12 else 4 if actor in (7,8) else 0
                frame = 5+walks+2*(mood-1)+int(frame in (3,4))
            poses.append(frame)
        rise, offsets = {}, {}
        # The device compositor already has the layer order. Only Studio
        # and inspection clients need the authored marks and state labels.
        if not render_only:
            front, points, events, states = [], {}, [], {}
        for loop in self.place.get('loops', ()):
            if len(loop)>2 and loop[2] in self.flags:
                poses.append(-1)
                continue
            count, ticks = loop[0], loop[1]
            if isinstance(ticks, int):
                poses.append((t // ticks) % count)
                phase = t % ticks
            else:
                phase = t % sum(ticks)
                for frame, hold in enumerate(ticks):
                    if phase < hold:
                        poses.append(frame)
                        break
                    phase -= hold
            if len(loop) > 3:
                layer = loop[3]
                actor = len(poses)-1
                if not render_only and layer.get('front'):
                    front.append(actor)
                w, h = layer['size']
                x, y = layer['at']
                m = layer['marks'][poses[-1]] if layer.get('marks') else {}
                px, py = m.get('pivot', (w//2, h))
                left = x-px-(self.x-self.walk[2])*layer.get('scroll', 0)//100
                if layer.get('drift'):
                    left = (left+w+t*layer['drift']) % (320+w)-w
                offsets[actor] = left-x+w//2
                rise[actor] = rise.get(actor, 0) + h-py
                if not render_only and m.get('points'):
                    points[actor] = {k:[left+p[0], y-py+p[1]] for k,p in m['points'].items()}
                if not render_only and m.get('event') and not phase:
                    events.append([actor, m['event']])
        elapsed = self.elapsed
        if self.traveler == 8 and elapsed < 10:
            poses[8] = 5 + elapsed % 4
            offsets[8] = elapsed*12
        elif self.traveler == 13 and elapsed < 14:
            poses[13] = 5 + elapsed % 4
            offsets[13] = elapsed*19
        elif self.traveler == 7 and elapsed < 15:
            poses[7] = 5 + elapsed % 4
            offsets[7] = elapsed*14
        # Keith patrols only around his own hotspot. He stops for conversation.
        if self.royal and self.room in (1, 7) and not self.pages and not self.menu and t%44 < 12:
            step = t%44
            poses[12] = (5 if step<6 else 9) + step%4
            offsets[12] = min(step, 12-step)*3
        mirrored = []
        anim = shot.get('animation')
        mood_cue = shot.get('expression')
        if self.director or self.active or self.positions or anim or mood_cue:
            for row in self.place['cast']:
                actor = row[0]
                if actor in self.positions:
                    x, y = self.positions[actor]
                    offsets[actor], rise[actor] = x-row[1], y-row[2]
            for actor in range(16):
                if actor and actor < 6:
                    continue
                if actor in self.hidden:
                    poses[actor] = -1
                    continue
                profile = self.profiles.get(actor)
                active = self.active and self.active[0] == actor
                expressive = actor == slot and expression not in ('auto', 'neutral')
                animate = anim and anim[0] == actor
                react = mood_cue and mood_cue[0] == actor
                if not profile and not active and not expressive and actor not in self.positions and not animate and not react:
                    continue
                talking = (slot is None or actor == slot) and speaker == (self.cast[actor-6] if actor else self.player)
                state = 'talk' if talking else 'idle'
                frame = age if talking else t
                if not actor and self.walking:
                    state, frame = 'walk', self.step//2
                if not actor and self.pickup >= 0:
                    state, frame = 'pickup', self.pickup
                if expressive:
                    state, frame = expression, age
                if active:
                    state, frame = self.active[1], self.beat
                if animate:
                    state, frame = anim[1], anim[2]
                if react:
                    state, frame = mood_cue[1], mood_cue[2]
                if not render_only:
                    states[actor] = state
                face = profile.get('facing', 'auto') if profile else 'auto'
                left = (self.facing.get(actor) if face == 'auto' else face) == 'left'
                walks = 8 if actor == 12 else 4 if actor in (7, 8) else 0
                moving = state in ('walk', 'exit', 'entrance')
                if state in ('shock', 'angry', 'worried', 'happy', 'reaction'):
                    mood = ('reaction', 'shock', 'angry', 'worried', 'happy').index(state) or 1
                    moods[actor] = mood
                    poses[actor] = (5+walks if actor else 30) + 2*(mood-1) + int(talking and frame%3 != 1)
                elif moving and (not actor or walks):
                    poses[actor] = (5 if actor else 0) + frame%4
                elif state == 'talk':
                    poses[actor] = (3+frame%2 if actor else 14+frame%4)
                elif not actor and state in ('pickup', 'use'):
                    poses[0] = 10 + min(3, frame*4//(self.active[3] if active else 7))
                elif not actor:
                    poses[0] = 26 if t%18 in (5,6,7,8,9,10) else 0
                clips = self.clips.get(actor)
                if clips:
                    frames = clips.get(state)
                    if not frames and moving:
                        frames = clips.get('walk')
                    if not frames and state in ('shock', 'angry', 'worried', 'happy'):
                        frames = clips.get('reaction')
                    if frames:
                        poses[actor] = frames[frame % len(frames)]
                if left:
                    mirrored.append(actor)
        for actor, x, y, w, h, marks in self.place.get('poseMarks', ()):
            if not actor:
                x, y = self.x, self.y
            if poses[actor] < 0:
                continue
            mark = marks[poses[actor]]
            if 'pivot' in mark:
                px, py = mark['pivot']
                if actor in mirrored:
                    px = w-px
                offsets[actor] = offsets.get(actor, 0) + w//2-px
                rise[actor] = h-py
            if not render_only and 'points' in mark:
                left = x-w//2+offsets.get(actor, 0)
                top = y-h+rise.get(actor, 0)
                points[actor] = {k:[left+(w-1-p[0] if actor in mirrored else p[0]), top+p[1]] for k,p in mark['points'].items()}
            if not render_only and mark.get('event'):
                events.append([actor, mark['event']])
        if 'actor' in shot:
            actor, lift = shot['actor']
            rise[actor] = rise.get(actor,0)+lift
        if spell:
            poses[2] = shot.get('swap',age)
        icons = []
        if self.menu and self.mode == 'bag':
            carried = self.items()
            if all(i in self.inventory for i in carried):
                icons = [self.inventory.index(i) for i in carried] + [-1 if self.blank else 22]
        card = []
        age = elapsed - (6 if self.loot else 0)
        if self.reward >= 0 and 0 <= age < 16:
            card = [self.reward, _CAPTIONS[self.reward], age]
        speech = self.speech(offsets, rise) if not card and not spell else []
        if 'dialogue' in shot:
            actor, words, phase = shot['dialogue']
            x,y = self.film_position(actor)
            speech = [x, 6, 0xffda78 if actor else 0xffffff, dialogue_lines(words)]
        portrait = -1
        if spell:
            portrait = (8-5)*5 + moods[8]
        elif not self.blank and (speech or (not self.menu and not self.pages)):
            actor = 0
            if slot is not None:
                actor = slot
            elif name in _CAST:
                actor = 6 + _CAST.index(name)
                if actor==6 and not (self.restored() or 0 < self.intro <= 7):
                    actor = 7
            portrait = (actor-5 if actor else 0)*5 + moods.get(actor,0)
        if 'portrait' in self.page and self.pages and not self.page['portrait']:
            portrait = -1
        face = slot if self.blank and slot is not None and self.page.get('portrait') and speech else -1
        focus = []
        if self.menu and self.mode == 'map' and self.cursor < len(self.menu)-1:
            focus = self.place['look'][self.cursor][:2]
        motion = {'shot':shot, 'poses':poses, 'offsets':offsets, 'rise':rise,
                  'mirrored':mirrored, 'bag':icons, 'card':card, 'focus':focus,
                  'face':face, 'portrait':portrait, 'speech':speech,
                  'loot':self.loot if elapsed < 12 else []}
        if not render_only:
            motion.update(front=front, states=states, busy=bool(self.active),
                          points=points, events=events, reactions=moods,
                          spell=poses[2] if spell else -1)
        return motion

    def restored(self):
        # Reveal the restored king as he feels his face, before the toast ends.
        return 'human' in self.flags or ('human' in self.pending and len(self.pages)<=5)

    def view(self):
        # The opening and two final tableaus have their own painted stages.
        stage = self.room if self.room < 8 else self.room+5
        if self.intro==8 and (self.shot or self.age<SPELL_FRAMES):
            return (12, self.x, self.y, self.pose, 'Royal sorcery', '', [], 0, True, [], False)
        if self.intro:
            stage = 8 if self.intro <= 7 else 9 if self.intro <= 14 else 0
        if self.royal and self.restored() and 7 in self.info.get("ids", range(8)):
            stage = 10
        if self.traveler == 8 and self.elapsed < 10:
            stage = 9
        if self.traveler == 13 and self.elapsed < 14:
            stage = 11
        if self.traveler == 7 and self.elapsed < 15:
            stage = 0
        spot = self.target()
        if self.pages:
            head, body = self.line()
            rows = []
        elif self.menu:
            head, body = self.look_heading() if self.mode=='map' else self.head, ''
            rows = self.menu
        else:
            head = '' if self.blank else self.place['name']
            body = ('Enter  /  ' + spot['name']) if spot else 'Enter  /  Look around'
            if self.blank and not spot:
                body = ''
            rows = []
        if self.active and not self.pages:
            head, body = '', ''
        if self.traveler == 7 and self.elapsed < 15:
            head, body = 'Throne Room', 'Off to the banquet...'
            return (stage, 160, 215, 0, head, body, [], 0, True, [], False)
        return (stage, self.x, self.y, self.pose, head, body, rows, self.cursor,
                bool(self.pages), [s['x'] for s in self.place['spots'] if s.get('hide') not in self.flags], self.title)
