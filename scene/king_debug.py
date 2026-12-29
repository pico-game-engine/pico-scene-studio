"""Desktop-only probes around the same Game methods used on PicoCalc.

The worker synchronously reads its next command when it reaches a stop.
Only the child waits. Studio can discard the entire session by closing stdin.
"""
import sys


class Requirement(str):
    """Keep distinct identities even for identical or empty requirements."""


class Cues(list):
    def pop(self, index):
        step = self[index]
        if isinstance(step, tuple):
            game.effect(step)
        return super().pop(index)


class DebugGame(Game):
    def checkpoint(self, load):
        self.talk("Save and load are disabled in Debug Scene.")

    def snapshot(self, paused=False):
        global send_font
        motion = self.motion()
        target = self.target()
        ranges = []
        for i, spot in enumerate(self.place['spots']):
            hidden = spot.get('hide') in self.flags or spot.get('actor') in self.hidden
            ranges.append(dict(spot=i, name=spot['name'], x=spot['x'], active=spot is target,
                               hidden=hidden, left=max(22, spot['x']-24), right=min(298, spot['x']+24)))
        areas = [[22, self.walk[0], 298, self.walk[1]]]
        for x, y, r, b in self.director.get('areas', ()):
            areas.append([max(22, x), y, min(298, r), b])
        actors = []
        for slot in [0]+[a[0] for a in self.place['cast']]:
            state = motion['states'].get(slot)
            if not state:
                state = 'walk' if not slot and self.walking else 'idle'
                if self.pages and self.line()[0] == (self.cast[slot-6] if slot else self.player):
                    state = 'talk'
                if not slot and self.pickup >= 0:
                    state = 'pickup'
            actors.append(dict(slot=slot, name=self.cast[slot-6] if slot else self.player,
                               state=state, pose=motion['poses'][slot], hidden=slot in self.hidden,
                               position=self.position(slot)))
        result = dict(view=self.view(), room=self.room, flags=[f for f in self.flags if f not in self.items()],
                      items=self.items(), paused=paused, actors=actors, motion=motion,
                      ranges=ranges, areas=areas, events=events, completed=self.completed,
                      variables=dict(x=self.x, y=self.y, tick=self.clock, page=self.page_number,
                                     cursor=self.cursor, pending=list(self.pending) if isinstance(self.pending,list) else []))
        if send_font:
            result.update(letters=[glyph(i).hex() for i in range(len(_ROWS))], pitch=LINE_HEIGHT)
            send_font = False
        print(json.dumps(result), flush=True)

    def visit(self, owner, field, token=0, **details):
        global stepping, stop_at
        if not owner:
            return
        room, spot, rule = owner
        index = nodes.get((spot, rule, field, token), -1) if room == start_room else -1
        events.append(dict(room=room, spot=spot, rule=rule, field=field, token=token,
                           index=index, **details))
        del events[:-64]
        if stepping or (index >= 0 and index in (stop_at, breakpoint_index)):
            if index == stop_at:
                stop_at = -1
            self.snapshot(True)
            receive()

    def has(self, conditions):
        owner = getattr(conditions, 'owner', None)
        if not owner or (self.probe is not None and owner != self.probe[1].owner):
            return super().has(conditions)
        self.visit(owner, 0)
        for i, word in enumerate(conditions.split()):
            passed = super().has(word)
            self.visit(owner, 1, i, passed=passed, expected=not word.startswith('!'),
                       actual=word.lstrip('!') in self.flags, name=word.lstrip('!'))
            if not passed:
                return False
        return True

    def apply(self, rule):
        self.owner = rule[1].owner
        self.effects = list(enumerate(rule[2].split()))
        self.said = False
        if not rule[3]:
            self.dialogue()
        super().apply(rule)

    def dialogue(self):
        if self.owner and not self.said:
            self.said = True
            self.visit(self.owner, 3)

    def present(self, index):
        super().present(index)
        if self.pages:
            self.dialogue()

    def advance(self):
        if self.queue and not isinstance(self.queue, Cues):
            self.queue = Cues(self.queue)
        super().advance()

    def effect(self, step):
        for i, word in self.effects:
            value = word
            if word.startswith('~'):
                actor, state, route, when, ticks = word[1:].split(':')
                value = (int(actor), state, route, int(ticks))
            if value == step:
                self.effects.remove((i, word))
                self.visit(self.owner, 2, i, effect=word)
                return

    def finish(self):
        # Game.finish mutates one token at a time. Stop immediately before
        # each mutation, including a delayed transfer after a pickup cue.
        pending = self.pending
        for i, word in enumerate(pending):
            self.pending = pending[i:]
            self.effect(word)
            self.pending = [word]
            super().finish()
        self.pending = []

    def launch(self, selected):
        spot = self.place['spots'][selected['spot']]
        rule = spot['rules'][selected['rule']]
        meta = rule[4] if len(rule)>4 else {}
        self.x = min(298, max(22, spot['x']))
        owner = rule[1].owner
        if spot.get('hide') in self.flags or spot.get('actor') in self.hidden:
            self.visit(owner, 0, blocked="Hidden interaction")
        elif rule[0].startswith('*') and rule[0][1:] not in self.items():
            self.visit(owner, 0, blocked="Missing "+rule[0][1:])
        elif meta.get('pair') and meta['pair'] not in self.items():
            self.visit(owner, 0, blocked="Missing "+meta['pair'])
        elif meta.get('pair'):
            self.combine(rule[0][1:], meta['pair'])
        else:
            # Isolate the chosen trigger, but respect the actual fallback
            # and once-only selection for the matching conversation branch.
            item = rule[0][1:] if rule[0].startswith('*') else None
            self.probe = rule
            choices = self.available(spot, meta.get('parent'), item)
            self.probe = None
            if any(r is rule for r in choices):
                self.apply(rule)
            elif super().has(rule[1]):
                self.visit(owner, 0, blocked="Unavailable reply, recipient or fallback")


def receive():
    global breakpoint_index, stepping
    line = sys.stdin.readline()
    if not line:
        sys.exit()
    request = json.loads(line)
    breakpoint_index = request.get('breakpoint', -1)
    stepping = request.get('action') == 'step'
    return request


story = json.loads(input())
rooms = story['rooms']
records = rooms[:8]+[None]*max(0,8-len(rooms))+[story['intro'],story['hints']]+story['endings']+rooms[8:]
for rid, room in enumerate(rooms):
    for s, spot in enumerate(room.get('spots', [])):
        for r, rule in enumerate(spot['rules']):
            rule[1] = Requirement(rule[1])
            rule[1].owner = (rid, s, r)
start_room = story['debugRoom']
nodes = {(v['spot'],v['rule'],v['field'],v['token']):v['index'] for v in story['nodes']}
send_font, events = True, []
story['info']['flow'] = True
game = DebugGame(records.__getitem__, '', story['info'])
game.title, game.menu, game.owner, game.effects, game.probe = False, [], None, [], None
game.flags = story['seed']
game.move(start_room)
stop_at = -1
while True:
    request = receive()
    if request.get('node'):
        stop_at = request['node']['index']
        game.launch(request['node'])
    elif 'button' in request:
        game.key(request['button'])
    # Dialogue and motion can defer a selected effect over several inputs.
    if not game.pending and not game.pages and not game.queue and not game.active:
        stop_at = -1
    game.snapshot()
