"""Recognize a quick horizontal shake during an active pin drag."""
from collections import deque


class PinShake:
    def __init__(self):
        self.samples = deque()
        self.blocked_until = float('-inf')

    def start(self, x, timestamp):
        self.samples.clear()
        if timestamp >= self.blocked_until:
            self.samples.append((timestamp, x))

    def update(self, x, timestamp, pixel_ratio):
        if timestamp < self.blocked_until:
            return False
        while self.samples and timestamp - self.samples[0][0] > 600:
            self.samples.popleft()
        self.samples.append((timestamp, x))
        previous_x = self.samples[0][1]
        minimum = max(1, int(30 * pixel_ratio))
        direction = travel = strokes = 0
        for _, position in self.samples:
            delta = position - previous_x
            previous_x = position
            if not delta:
                continue
            sign = 1 if delta > 0 else -1
            if direction and direction != sign:
                strokes += travel >= minimum
                travel = 0
            direction = sign
            travel += abs(delta)
        if strokes + (travel >= minimum) < 5:
            return False
        self.samples.clear()
        self.blocked_until = timestamp + 1000
        return True
