# SPDX-License-Identifier: GPL-2.0-only
"""Adaptive temperature-targeted chassis cooling."""

import math
import time


class AdaptiveCooling:
    LEVELS = (45, 50, 60, 75, 100)
    TARGETS = (38, 45, 50)

    def __init__(self, target=45, clock=None):
        self.clock = clock if clock is not None else time.monotonic
        self.set_target(target)

    def set_target(self, target):
        if type(target) is not int or not 38 <= target <= 60:
            raise ValueError("Invalid temperature target")

        self.target = target
        # Rising thresholds for 50, 60, 75 and 100 percent. A sustained
        # temperature error has a finite demand, independent of poll count.
        self.steps = (target, target + 3, target + 7, min(target + 12, 68))
        self.index = None
        self.cool_since = None
        self.last_sample = None
        self.last_change = None

    def update(self, temperature, *, emergency=False):
        if not math.isfinite(temperature) or not 0 < temperature <= 125:
            raise ValueError("Invalid temperature reading")

        now = self.clock()
        if self.last_sample is not None and not 0 <= now - self.last_sample <= 3:
            # A sampling gap is not evidence of sustained cooling.
            self.cool_since = self.last_change = None
        self.last_sample = now

        requested = sum(temperature >= step for step in self.steps)
        if emergency:
            requested = len(self.steps)

        if self.index is None or requested == len(self.steps):
            # The kernel independently enforces spin-up on takeover.
            self.index = requested
            self.last_change = now
            self.cool_since = None
        elif requested > self.index:
            self.cool_since = None
            if self.last_change is None or now - self.last_change >= 1:
                self.index += 1
                self.last_change = now
        elif requested < self.index and temperature <= self.steps[self.index - 1] - 2:
            # Shed excess speed quickly after a large drop, then settle
            # more slowly near the next threshold to avoid audible cycling.
            delay = 1 if self.index - requested >= 2 else 3
            if self.cool_since is None:
                self.cool_since = now
            elif now - self.cool_since >= delay:
                self.index -= 1
                self.last_change = self.cool_since = now
        else:
            self.cool_since = None

        return self.LEVELS[self.index]
