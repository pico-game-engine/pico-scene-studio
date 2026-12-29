"""Separate warm SD timing sample for creator_board.py --king-timing."""


class TimedFile:
    def __init__(self, source):
        self.source = source
        self.read = source.read
        self.readline = source.readline
        self.seeks = self.reads = self.seek_us = self.read_us = 0
        self.sizes = {}

    def seek(self, offset):
        start = ticks_us()
        result = self.source.seek(offset)
        self.seek_us += ticks_diff(ticks_us(), start)
        self.seeks += 1
        return result

    def readinto(self, data):
        start = ticks_us()
        result = self.source.readinto(data)
        self.read_us += ticks_diff(ticks_us(), start)
        self.reads += 1
        size = len(data)
        self.sizes[size] = self.sizes.get(size, 0) + 1
        return result


def measure_io(g, events, releases):
    gc.collect()
    print("Warm heap", gc.mem_free(), "frames per layer", [len(layer[9]) if len(layer)>9 else 1 for layer in game.adv_layers])
    source = game.adv_file
    trace = TimedFile(source)
    game.adv_file = trace
    try:
        x = g.x
        start = ticks_us()
        for i in range(16):
            g.key(game.TICK)
            game.adv_paint(vm.draw)
            game.run(vm, events[i%2])
            game.run(vm, releases[i%2])
        elapsed = ticks_diff(ticks_us(), start)
        assert g.x == x
        print("Warm 16 cycles us", elapsed, "seeks/us", trace.seeks, trace.seek_us,
              "reads/us", trace.reads, trace.read_us, "by size", trace.sizes)
    finally:
        game.adv_file = source
