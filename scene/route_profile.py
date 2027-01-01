# Injected by Studio only for an explicitly traced route. Keep at most
# 24 update durations on the device. Flush between ticks, never inside run().
class RouteProfile:
    def __init__(self):
        self.originals = {}
        self.durations = [0]*24
        self.used = 0
        self.first = 0
        self.low = gc.mem_free()
        self.costs = [0]*10
        self.misses = self.collections = self.pause = self.nested = 0

    def wrap(self, fn, index):
        # Exclude nested measured calls, e.g. rules dispatched by input,
        # or a streamed frame decoded while painting a moving formation.
        def timed(*args):
            parent = self.nested
            self.nested = 0
            start = time.ticks_us()
            try:
                return fn(*args)
            finally:
                dt = time.ticks_diff(time.ticks_us(), start)
                self.costs[index] += dt-self.nested
                self.nested = parent+dt
                if index == 2:
                    self.misses += 1
                if index == 8:
                    self.collections += 1
                    self.pause = max(self.pause, dt)
        return timed

    def attach(self, game):
        for i, key in enumerate(("_input", "_rules", "_read_frame", "_draw",
                                 "_paint_platform", "_paint_flight", "_draw_hud",
                                 "_tile_swap", "_tile_collect", "_read_tone")):
            fn = getattr(game, key)
            self.originals[key] = fn
            setattr(game, key, self.wrap(fn, i))
        self.originals["collect"] = game.collect
        game.collect = self.wrap(game.collect, 8)

    def detach(self, game):
        for key in self.originals:
            setattr(game, key, self.originals[key])
        self.originals.clear()

    def tick(self, elapsed, boundary):
        self.durations[self.used] = elapsed
        self.used += 1
        self.low = min(self.low, gc.mem_free())
        if self.used < 24 and not boundary:
            return
        block = {"first": self.first, "us": self.durations[:self.used],
                 "lowBytes": self.low, "costs": self.costs, "misses": self.misses,
                 "collections": self.collections, "maxGcUs": self.pause}
        if boundary:
            start = time.ticks_us()
            gc.collect()
            block["probeGcUs"] = time.ticks_diff(time.ticks_us(), start)
            block["freeBytes"] = gc.mem_free()
        print("STUDIO_TRACE", json.dumps(block))
        self.first += self.used
        self.used = 0
        for i in range(len(self.costs)):
            self.costs[i] = 0
        self.misses = self.collections = self.pause = self.nested = 0
        self.low = 0x3fffffff
