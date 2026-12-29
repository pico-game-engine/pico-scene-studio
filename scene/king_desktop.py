# Studio supplies the bundled story as data. No user project code is executed.
import sys
def unpack(story):
    rooms = story['rooms']
    return (rooms[:8] + [None]*max(0, 8-len(rooms)) + [story['intro'], story['hints']]
            + story['endings'] + rooms[8:])


story = json.loads(input())
records = unpack(story)
game = Game(records.__getitem__, sys.argv[1], story.get('info'))
if '--room' in sys.argv:
    game.flags = story.get('carry', [])
    game.title = False
    game.menu = []
    game.move(int(sys.argv[sys.argv.index('--room') + 1]))
# Transfer the indexed alphabet just once, independently of animation ticks.
send_font = '--sprites' in sys.argv
for line in sys.stdin:
    request = json.loads(line)
    if isinstance(request, dict) and 'sample' in request:
        # Absolute samples use a fresh playback state and no save slot.
        game = Game(records.__getitem__, '', story.get('info'))
        game.title, game.menu = False, []
        game.move(request['room'])
        game.film = request['sample']
        tick = request['tick']
        game.clock = game.age = tick
        if game.film.get('opening'):
            game.intro = 8
            game.pages = ['King: ...']
        game.sample_film(tick)
        request = []
    elif isinstance(request, dict):
        records[:] = unpack(request)
        game.place = records[game.room if game.room < 8 else game.room+5]
        game.bind_motion()
        continue
    for button in request:
        game.key(button)
    result = dict(completed=game.completed, view=game.view(), flags=game.flags, motion=game.motion())
    result["history"] = game.history
    if send_font:
        result['letters'] = [glyph(i).hex() for i in range(len(_ROWS))]
        result['pitch'] = LINE_HEIGHT
        send_font = False
    print(json.dumps(result), flush=True)
