# SPDX-License-Identifier: GPL-2.0-only
"""Adaptive temperature-targeted chassis cooling."""

import math
import time


class AdaptiveCooling:
    LEVELS = (45, 50, 60, 75, 100)
    TARGETS = (38, 45, 50)

    def __init__(self, target=45, clock=None):
        self.clock = clock if clock is not None else time.monotonic
        self.index = 2
        self.set_target(target)

    def set_target(self, target):
        if type(target) is not int or not 38 <= target <= 60:
            raise ValueError("Invalid temperature target")

        self.target = target
        self.cool_since = None
        self.last_sample = None

    def update(self, temperature):
        if not math.isfinite(temperature) or not 0 < temperature <= 125:
            raise ValueError("Invalid temperature reading")

        now = self.clock()
        error = temperature - self.target

        if self.last_sample is not None:
            if now < self.last_sample or now - self.last_sample > 3:
                self.cool_since = None

        self.last_sample = now

        if temperature >= 68 or error >= 12:
            self.index = 4
            self.cool_since = None

        elif error >= 2:
            self.index = min(4, self.index + 1)
            self.cool_since = None

        elif error <= -2:
            if self.cool_since is None:
                self.cool_since = now

            elif now - self.cool_since >= 10:
                self.index = max(0, self.index - 1)
                self.cool_since = now

        else:
            self.cool_since = None

        return self.LEVELS[self.index]
