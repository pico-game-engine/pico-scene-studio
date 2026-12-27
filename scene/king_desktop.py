# Studio supplies the bundled story as data. No user project code is executed.
import sys
def unpack(story):
    return story['rooms'] + [story['intro'], story['hints']] + story['endings']


records = unpack(json.loads(input()))
game = Game(records.__getitem__, sys.argv[1])
if '--room' in sys.argv:
    game.title = False
    game.menu = []
    game.move(int(sys.argv[sys.argv.index('--room') + 1]))
# Transfer the indexed alphabet just once, independently of animation ticks.
send_font = '--sprites' in sys.argv
for line in sys.stdin:
    request = json.loads(line)
    if isinstance(request, dict):
        records[:] = unpack(request)
        game.place = records[game.room]
        continue
    for button in request:
        game.key(button)
    result = dict(view=game.view(), flags=game.flags, motion=game.motion())
    if send_font:
        result['letters'] = [glyph(i).hex() for i in range(len(_ROWS))]
        result['pitch'] = LINE_HEIGHT
        send_font = False
    print(json.dumps(result), flush=True)
