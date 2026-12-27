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


_ADVANCES = bytes([_advance(rows) for rows in _ROWS])


def glyph(index):
    # Shared 8-bit sprite indices for Studio and framebuf. A 4x4 outline
    # behind each 2x2 stroke keeps the inside counters open at native size.
    w = _ADVANCES[index]
    pixels = bytearray(w*LINE_HEIGHT)
    for ink in (1, 2):
        size = 6-ink*2
        for y, row in enumerate(_ROWS[index]):
            x = w-4
            while row:
                if row & 1:
                    start = (2*y+ink-1)*w + x+ink-1
                    for i in range(size):
                        for j in range(size):
                            pixels[start+i*w+j] = ink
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
    def __init__(self, read, slot, info=None):
        self.info = info or {}
        self.royal = self.info.get('king', True)
        self.blank = self.info.get('blank', False)
        self.inventory = self.info.get('items', ()) if self.blank else _ITEMS
        self.player = 'Player' if self.blank else 'Pip'
        self.cast = tuple('Character '+str(i+1) for i in range(10)) if self.blank else _CAST
        self.completed = False
        self.last_words, self.lines = None, []
        self.examined = set()
        self.read = read
        self.slot = slot
        self.title = not self.blank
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
        self.move(self.info.get('start', 0), 100 if self.title else 42)
        if self.title:
            self.choose(self.info.get('title', 'A Slightly Dead King'), ['New game', 'Continue', 'Controls'], 'title')

    def move(self, room, x=42):
        self.room = room
        self.x, self.y = x, 215
        self.pose = self.step = 0
        self.place = None
        gc.collect()
        self.place = self.read(room if room < 8 else room+5)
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
            if spot.get('hide') in self.flags:
                continue
            d = abs(self.x - spot['x'])
            if d < distance:
                best, distance = spot, d
        return best

    def talk(self, speech, effect=''):
        self.age = 0
        self.menu = []
        self.pending = effect.split()
        self.pages = speech.split('|') if speech else []
        if not self.pages:
            self.finish()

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

    def options(self):
        spot = self.target()
        if not spot:
            self.map()
            return
        self.actions = [r for r in spot['rules'] if not r[0].startswith('*') and self.has(r[1])]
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
        key = (self.room, self.cursor)
        again = len(row)>4 and key in self.examined
        if len(row)>4:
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

    def apply(self, rule):
        self.actions = []
        self.talk(rule[3] or ('The End' if 'end' in rule[2].split() else ''), rule[2])

    def use(self, item):
        spot = self.target()
        if spot:
            for rule in spot['rules']:
                if rule[0] == '*' + item and self.has(rule[1]):
                    self.apply(rule)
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
        if not self.royal:
            self.talk('M to look around. I for inventory.' if self.blank else 'Pip: M lets me look around. I opens my pockets.')
            return
        for cond, first, second in self.read(9):
            if self.has(cond):
                self.talk("Hint: " + (second if self.hint == first else first))
                self.hint = first
                return

    def checkpoint(self, load):
        try:
            if not self.slot:
                raise ValueError()
            if load:
                with open(self.slot) as f:
                    version, room, x, y, flags = json.load(f)
                if (version != 'king1' or type(room) != int or room not in self.info.get('ids', range(8))
                    or type(x) != int or not 22 <= x <= 298 or type(y) != int or not 56 <= y <= 234
                    or type(flags) != list or not all(type(v) == str and v for v in flags)):
                    raise ValueError()
                self.move(room, x)
                self.x = x
                y = min(self.walk[1], max(self.walk[0], y))
                # Earlier saves allowed showing the ticket before calling the mirror.
                if 'exposed' in flags and 'called' not in flags:
                    flags.append('called')
                self.y, self.flags, self.title = y, flags, False
                self.menu = []
            else:
                with open(self.slot, 'w') as f:
                    json.dump(['king1', self.room, self.x, self.y, self.flags], f)
                self.talk("Progress saved." if self.blank else "Pip: Progress saved. Even the embarrassing bits.")
        except (OSError, ValueError, TypeError):
            self.talk(self.player + (": No usable save." if load else ": I couldn't write the save."))

    def select(self):
        n = self.cursor
        mode = self.mode
        last = n == len(self.menu)-1
        self.menu = []
        if mode == 'title':
            if n == 0:
                self.title = False
                if self.royal:
                    self.intro = 1
                    self.talk(self.read(8))
                else:
                    self.move(self.info.get('start', 0))
            elif n == 1:
                self.checkpoint(True)
            else:
                self.talk("Pip: Walk with the arrows. Enter interacts. Up and Down choose. Esc backs out.|Pip: I opens the bag. H hints twice. S saves. L loads. M lets me look around.|Pip: The guests won't arrive until we're ready. Take your time.")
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
            self.use(self.items()[n])
        elif mode == 'confirm':
            self.checkpoint(self.loading)
        elif mode == 'journal':
            self.key((BAG, HINT, 11, SAVE, LOAD)[n])

    def key(self, k):
        if k == TICK:
            self.clock = (self.clock + 1) % 65520
            self.age = min(60, self.age+1)
            if self.pickup >= 0:
                self.pickup = self.pickup+1 if self.pickup < 6 else -1
            self.elapsed = min(60, self.elapsed+1)
            return
        if k == IDLE:
            self.pose = 6 if self.pose in (7, 8, 9) else 0 if self.pose in (1, 2, 3) else self.pose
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
            if self.pages:
                if self.intro:
                    self.intro += 1
                    if self.intro in (15, 18):
                        self.traveler = 8 if self.intro == 15 else 13
                return
            self.intro = 0
            if self.mode == 'observing':
                self.map()
                return
            self.finish()
            if self.title:
                self.__init__(self.read, self.slot, self.info)
            elif 'end' in self.flags:
                self.flags.remove('end')
                if self.info.get('flow'):
                    self.completed = True
                    return
                self.title = True
                if not self.royal:
                    self.__init__(self.read, self.slot, self.info)
                    return
                self.talk(self.read(10 if 'human' in self.flags else 11 if 'bones' in self.flags else 12)
                          + ('|Pip: The wizard now answers complaints. The echo down there is wonderful.' if 'trial' in self.flags else '')
                          + '|The End: A Slightly Dead King. No monarchs were permanently inconvenienced.')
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
            self.x = min(298, max(22, self.x + (0, 0, 5, -5)[k]))
            self.y = min(self.walk[1], max(self.walk[0], self.y + (-4, 4, 0, 0)[k]))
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
            self.choose('Journal', ['Inventory', 'Hint', 'Look around', 'Save', 'Load', 'Leave'], 'journal')

    def speech(self, offsets):
        if not self.pages or (self.title and self.room == 0):
            return []
        view = self.view()
        stage, name, words = view[0], view[4], view[5]
        actors = self.place['cast']
        if stage in (8, 9):
            actors = ((6 if stage == 8 else 7,160,169), (8,246,184))
        if name == self.player:
            x, bottom, color = self.x, self.y-61, 0xffffff
        else:
            for placement in actors:
                actor, x, feet = placement[:3]
                if self.cast[actor-6] == name:
                    x += offsets.get(actor, 0)
                    bottom = head_top(actor, feet)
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
            center += offsets.get(actor, 0)
            if left-22 <= center <= left+self.line_width+22:
                bottom = min(bottom, head_top(actor, feet))
        return [x, max(4, bottom-LINE_HEIGHT*len(self.lines)), color, self.lines]

    def reactions(self, name):
        # Cues and rule outcomes survive dialogue rewrites. The listeners
        # can react to what the speaker just did, even in a silent pause.
        if self.blank:
            return {}
        if self.intro:
            pip, king, wizard = _OPENING[self.intro-1]
            return {0:pip, 6:king, 7:king, 8:wizard}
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



    def motion(self):
        # Pose 0 is Pip, 1 is the room, 6..15 match the cast art numbers.
        # Never advance story state, consume a key or delay movement for a pose.
        t, age = self.clock, self.age
        speaker = name = ''
        spell = self.intro == 8 and age < SPELL_FRAMES
        if self.pages and not spell:
            parts = self.pages[0].split(': ', 1)
            name = parts[0] if len(parts) == 2 else self.player
            if age < min(32, 4+len(parts[-1])//3) and parts[-1].strip('. '):
                speaker = name
        moods = self.reactions(name)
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
            if speaker == self.cast[i]:
                frame = (3, 0, 4, 1, 3, 4, 0, 3, 1)[age % 9]
            actor = 6+i
            mood = moods.get(actor)
            if mood:
                # The reaction pairs follow idle, talking and any walk cycle.
                walks = 8 if actor==12 else 4 if actor in (7,8) else 0
                frame = 5+walks+2*(mood-1)+int(frame in (3,4))
            poses.append(frame)
        for loop in self.place.get('loops', ()):
            if len(loop)>2 and loop[2] in self.flags:
                poses.append(-1)
                continue
            count, ticks = loop[0], loop[1]
            if isinstance(ticks, int):
                poses.append((t // ticks) % count)
            else:
                phase = t % sum(ticks)
                for frame, hold in enumerate(ticks):
                    if phase < hold:
                        poses.append(frame)
                        break
                    phase -= hold
        elapsed = self.elapsed
        offsets = {}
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
        icons = []
        if self.menu and self.mode == 'bag':
            carried = self.items()
            if all(i in self.inventory for i in carried):
                icons = [self.inventory.index(i) for i in carried] + [-1 if self.blank else 22]
        card = []
        age = elapsed - (6 if self.loot else 0)
        if self.reward >= 0 and 0 <= age < 16:
            card = [self.reward, _CAPTIONS[self.reward], age]
        speech = self.speech(offsets) if not card and not spell else []
        portrait = -1
        if spell:
            portrait = (8-5)*5 + moods[8]
        elif not self.blank and (speech or (not self.menu and not self.pages)):
            actor = 0
            if name in _CAST:
                actor = 6 + _CAST.index(name)
                if actor==6 and not (self.restored() or 0 < self.intro <= 7):
                    actor = 7
            portrait = (actor-5 if actor else 0)*5 + moods.get(actor,0)
        focus = []
        if self.menu and self.mode == 'map' and self.cursor < len(self.menu)-1:
            focus = self.place['look'][self.cursor][:2]
        return dict(poses=poses, offsets=offsets, bag=icons, card=card, focus=focus,
                    portrait=portrait, reactions=moods, spell=poses[2] if spell else -1,
                    speech=speech,
                    loot=self.loot if elapsed < 12 else [])

    def restored(self):
        # Reveal the restored king as he feels his face, before the toast ends.
        return 'human' in self.flags or ('human' in self.pending and len(self.pages)<=5)

    def view(self):
        # The opening and two final tableaus have their own painted stages.
        stage = self.room if self.room < 8 else self.room+5
        if self.intro==8 and self.age<SPELL_FRAMES:
            return (12, self.x, self.y, self.pose, 'Royal sorcery', '', [], 0, True, [], False)
        if self.intro:
            stage = 8 if self.intro <= 7 else 9 if self.intro <= 14 else 0
        if self.royal and self.restored():
            stage = 10
        if self.traveler == 8 and self.elapsed < 10:
            stage = 9
        if self.traveler == 13 and self.elapsed < 14:
            stage = 11
        if self.traveler == 7 and self.elapsed < 15:
            stage = 0
        spot = self.target()
        if self.pages:
            line = self.pages[0].split(': ', 1)
            head, body = line if len(line) == 2 else (self.player, line[0])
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
        if self.traveler == 7 and self.elapsed < 15:
            head, body = 'Throne Room', 'Off to the banquet...'
            return (stage, 160, 215, 0, head, body, [], 0, True, [], False)
        return (stage, self.x, self.y, self.pose, head, body, rows, self.cursor,
                bool(self.pages), [s['x'] for s in self.place['spots'] if s.get('hide') not in self.flags], self.title)
