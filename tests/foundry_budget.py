"""Beat Foundry real-time test in the Picoware simulator and creator_board.

Drive the unmodified player's decoded input path. Poll on empty keyboard
frames between presses and releases. Times measure software, not the switch,
LCD response or the waveform. The caller supplies game and vm.
"""
import gc
from time import ticks_us, ticks_ms, ticks_diff, sleep_ms


class SpeakerProbe:
    # Observe the real play_note call. Avoid growing a trace during gameplay.
    def __init__(self, audio):
        self.audio = audio
        self.reset()

    def reset(self):
        self.count = 0
        self.times = [0]*110
        self.pitches = [0]*110
        self.ends = [0]*110

    def make_note(self, left, right, duration):
        # Firmware can expose left_frequency as a bound setter. Capture
        # the constructor argument and pass the unmodified native note on.
        self.hz = left
        return self.constructor(left, right, duration)

    def play_note(self, note):
        when = ticks_ms()
        self.audio.play_note(note)
        if self.hz:
            self.times[self.count] = when
            self.pitches[self.count] = self.hz
            self.count += 1
        elif self.count:
            self.ends[self.count-1] = when

    def verify(self, notes, start):
        pitches = (262,294,330,349,392,440,494)
        pos = count = latest = release = total = 0
        while pos < len(notes):
            tick, lane, length = notes[pos]
            pos += 1
            while pos < len(notes) and notes[pos][0] == tick:
                lane = max(lane, notes[pos][1])
                pos += 1
            assert self.pitches[count] == pitches[lane], (count, tick, self.pitches[count])
            late = ticks_diff(self.times[count], start)-game._beat_time(tick)
            off = ticks_diff(self.ends[count], start)-game._beat_time(tick+max(1,length))
            assert 0 <= late <= 55 and 0 <= off <= 55, (tick, late, off)
            latest = max(latest, late)
            release = max(release, off)
            total += late
            count += 1
        assert self.count == count
        print("Matched attacks", count, "max_late_ms", latest,
              "mean_late_us", total*1000//count, "max_release_ms", release)


def budget(speaker):
    if not speaker:
        return campaign(None)
    import picoware.system.audio as audio_module
    probe = SpeakerProbe(vm.audio)
    probe.constructor = audio_module.AudioNote
    attr = "_audio" if hasattr(vm, "_audio") else "audio"
    setattr(vm, attr, probe)
    try:
        audio_module.AudioNote = probe.make_note
        campaign(probe)
    finally:
        audio_module.AudioNote = probe.constructor
        setattr(vm, attr, probe.audio)


def campaign(probe):
    assert game._screen["kind"] == "menu"
    center = game.BUTTON_CENTER
    idle = (0, 0, 0)
    for stage in range(5):
        if probe:
            probe.reset()
        gc.collect()
        launch = ticks_us()
        game.run(vm, (1, center, center))
        game.run(vm, (3, center, -1))
        load = ticks_diff(ticks_us(), launch)
        assert game._mode == "walking" and game.GAME["beatmap"]["machine"] == stage
        b = game._beat
        chart = game.GAME["beatmap"]
        notes = chart["notes"]
        # Schedule before measurement. Simultaneous notes are delivered as
        # individual key edges in successive polls, as on the PicoCalc FIFO.
        edges = []
        for tick, lane, length in notes:
            key = game._lanes[lane]
            edges.append((game._beat_time(tick), (1, key, key)))
            edges.append((game._beat_time(tick+length)+45, (3, key, -1)))
        edges.sort()
        pos = frames = gap = hits = polls = max_late = 0
        start = b["start"]
        elapsed = 0
        last_seen = b["seen"]
        histogram = [0]*256
        longest = 0
        gc.collect()
        low = gc.mem_free()
        last = begin = ticks_us()
        while game._mode == "walking" and elapsed < 45000:
            elapsed = ticks_diff(ticks_ms(), start)
            event = idle
            if pos < len(edges) and elapsed >= edges[pos][0]:
                event = edges[pos][1]
                if event[0] == 1:
                    hits += 1
                    max_late = max(max_late, elapsed-edges[pos][0])
                pos += 1
            before = ticks_us()
            gap = max(gap, ticks_diff(before, last))
            last = before
            game.run(vm, event)
            cost = ticks_diff(ticks_us(), before)
            polls += 1
            if b["seen"] != last_seen:
                last_seen = b["seen"]
                histogram[min(cost//1000,255)] += 1
                frames += 1
                longest = max(longest, cost)
            low = min(low, gc.mem_free())
            if cost < 1000:
                sleep_ms(1)
        duration = ticks_diff(ticks_us(), begin)
        gc.collect()
        post = gc.mem_free()
        count = 0
        for p95 in range(len(histogram)):
            count += histogram[p95]
            if count*100 >= frames*95:
                break
        print("Foundry",stage+1,"speaker",bool(probe),"load_us",load,"run_us",duration,
              "polls",polls,"frames",frames,"p95_ms_floor",p95,"max_us",longest,
              "gap_us",gap,"press_late_ms",max_late,"low",low,"post_gc",post,
              "perfect",b["perfect"],"hits",b["hits"],"miss",b["misses"],
              "tone_calls",probe.count if probe else 0)
        assert game._mode == "won" and not game._failed
        assert hits == b["hits"] == len(notes) and not b["misses"]
        if probe:
            probe.verify(notes, start)
        assert b["shifted"] == (stage == 4)
    game.run(vm, (1, center, center))
    game.run(vm, (3, center, -1))
    assert game._screen["kind"] == "over"
    print("Foundry campaign complete")
