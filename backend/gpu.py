#!/usr/bin/python3 -I
# SPDX-License-Identifier: GPL-2.0-only
"""Isolated NVML worker. Only the chassis daemon can renew a GPU curve."""
import ctypes as c
import os
from pathlib import Path
import signal
import socket
import sys
import time

BASE = Path("/run/aurora-gpu")
MARK = BASE / "manual"


def target(temp, nodes, last):
    if not 0 < temp < 125:
        raise ValueError("Invalid GPU sensor")
    for level, threshold in zip((100, 75, 60), reversed(nodes)):
        if temp >= threshold or (last >= level and temp > threshold - 2):
            return level
    return 45


def parse(raw):
    nodes = tuple(map(int, raw.split()))
    if len(nodes) != 3 or not 40 <= nodes[0] <= nodes[1]-2 <= nodes[2]-4 <= 71:
        raise ValueError("Invalid GPU thresholds")
    return nodes


class Card:
    def __init__(self):
        self.lib = c.CDLL("libnvidia-ml.so.1")
        self.dev = c.c_void_p()
        if self.lib.nvmlInit_v2():
            raise OSError("NVML unavailable")
        n = c.c_uint()
        if (self.lib.nvmlDeviceGetCount_v2(c.byref(n)) or n.value != 1 or
                self.lib.nvmlDeviceGetHandleByIndex_v2(0, c.byref(self.dev))):
            raise OSError("Expected one NVIDIA GPU")
        self.count = self.get("NumFans")
        if not 1 <= self.count <= 4:
            raise OSError("Unsupported fan count")
        self.last = 0

    def call(self, op, *args):
        rc = getattr(self.lib, "nvmlDevice" + op)(self.dev, *args)
        if rc:
            raise OSError(f"{op}: NVML {rc}")

    def get(self, name, *args):
        out = c.c_uint()
        self.call("Get" + name, *args, c.byref(out))
        return out.value

    def reset(self):
        if not MARK.exists():
            return
        errors = []
        for fan in range(self.count):
            try:
                if self.get("FanControlPolicy_v2", fan) == 0:
                    continue
                self.call("SetDefaultFanSpeed_v2", fan)
                if self.get("FanControlPolicy_v2", fan) != 0:
                    raise OSError("GPU auto unconfirmed")
            except (OSError, AttributeError) as e:
                errors.append(e)
        if errors:
            raise errors[0]
        MARK.unlink()
        self.last = 0

    def check(self):
        lo, hi = c.c_uint(), c.c_uint()
        self.call("GetMinMaxFanSpeed", c.byref(lo), c.byref(hi))
        if lo.value > 45 or hi.value != 100:
            raise OSError("Unsupported fan range")
        for op in ("SetFanSpeed_v2", "SetDefaultFanSpeed_v2"):
            getattr(self.lib, "nvmlDevice" + op)
        for fan in range(self.count):
            if self.get("FanControlPolicy_v2", fan) != 0:
                raise OSError("GPU already in manual mode")
            self.get("TargetFanSpeed", fan)

    def update(self, nodes):
        temp = self.get("Temperature", 0)
        speed = target(temp, nodes, self.last)
        if not self.last:
            self.check()
            MARK.touch()
        for fan in range(self.count):
            if self.last != speed:
                self.call("SetFanSpeed_v2", fan, speed)
            if (self.get("FanControlPolicy_v2", fan) != 1 or
                    self.get("TargetFanSpeed", fan) != speed):
                raise OSError("GPU target unconfirmed")
        self.last = speed
        return f"GPU {temp}°C · target {speed}%"


def run():
    if "reset" in sys.argv:
        if MARK.exists():
            Card().reset()
        return
    card = Card()
    card.reset()
    card.check()
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    path = BASE / "control"
    path.unlink(missing_ok=True)
    nodes = None
    clock = lambda: time.clock_gettime(time.CLOCK_BOOTTIME)
    expires = 0
    watchdog = os.environ.get("NOTIFY_SOCKET")
    with socket.socket(socket.AF_UNIX) as server, socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as notify:
        server.bind(str(path))
        path.chmod(0o660)
        server.listen(2)
        server.settimeout(1)
        try:
            while True:
                if watchdog:
                    notify.sendto(b"WATCHDOG=1", watchdog.replace("@", "\0", 1))
                if nodes and clock() >= expires:
                    card.reset()
                    nodes = None
                try:
                    conn, _ = server.accept()
                except TimeoutError:
                    if nodes:
                        card.update(nodes)
                    continue
                with conn:
                    conn.settimeout(.4)
                    try:
                        data = conn.recv(32)
                        if data == b"temperature":
                            reply = str(card.get("Temperature", 0))
                        elif data == b"auto":
                            card.reset()
                            nodes = None
                            reply = "GPU firmware"
                        else:
                            nodes = parse(data)
                            reply = card.update(nodes)
                            expires = clock() + 10
                        conn.sendall(reply.encode())
                    except (ValueError, OSError, AttributeError) as error:
                        card.reset()
                        nodes = None
                        print(error, file=sys.stderr, flush=True)
                        raise
        finally:
            card.reset()


if __name__ == "__main__":
    run()
