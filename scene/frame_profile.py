# Included only when a room uses the Performance profiler node.
from time import ticks_us


class _Profile:
    def __init__(self):
        self.history = []
        self.costs = {}
        self.last = ticks_ms()
        self.hot = 0

    def action(self,index,start):
        us = ticks_diff(ticks_us(),start)
        if index not in self.costs:
            self.costs[index] = [0,0]
        record = self.costs[index]
        record[0] += us
        record[1] += 1
        if not self.hot or self.costs[self.hot][0]<record[0]:
            self.hot = index

    def show(self,draw):
        now = ticks_ms()
        elapsed = max(1,ticks_diff(now,self.last))
        self.last = now
        if len(self.history)>=24:
            self.history.pop(0)
        self.history.append((elapsed,mem_free()//1024))
        fps = len(self.history)*1000//sum(row[0] for row in self.history)
        heap = self.history[-1][1]
        draw.fill_rectangle(Vector(0,0),Vector(320,40),0x10e4)
        label = "%d FPS %dKB %dms"%(fps,heap,_frame_cost)
        if self.hot:
            cost,n = self.costs[self.hot]
            label += " #%d %dus"%(self.hot,cost//n)
        draw.text(Vector(4,2),label,0xffff)
        for i,(ms,kb) in enumerate(self.history):
            a,b = min(19,1+ms//6),min(19,1+kb//10)
            draw.fill_rectangle(Vector(4+13*i,39-a),Vector(5,a),0xfac0)
            draw.fill_rectangle(Vector(10+13*i,39-b),Vector(5,b),0x5dd5)
