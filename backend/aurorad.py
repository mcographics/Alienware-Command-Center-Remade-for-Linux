#!/usr/bin/python3 -I
# SPDX-License-Identifier: GPL-2.0-only
"""Remade for Linux — user-independent Aurora R6 chassis controller."""
import json
import logging
import os
from pathlib import Path
import re
import signal
import socket
import struct
import time

GUID = "A70591CE-A997-11DA-B012-B622A1EF5492"
DEFAULT = "curve 51 59 68 38 42 46"
PWM = {45: 115, 50: 128, 60: 153, 75: 191, 100: 255}
STATE = Path("/var/lib/aurora-r6/mode.json")
MAX = "fixed 100"


def validate(value):
    if value == "auto":
        return value
    if not isinstance(value, str) or not re.fullmatch(
            r"(manual|fixed|curve)( [1-9][0-9]{1,2}){1,15}", value):
        raise ValueError("Invalid fan command")
    mode, *args = value.split()
    nums = list(map(int, args))
    if mode in ("fixed", "manual"):
        if len(nums) != (1 if mode == "fixed" else 2) or not all(n in PWM for n in nums):
            raise ValueError("Unsupported duty")
    else:
        if len(nums) not in (6, 12, 15):
            raise ValueError("Invalid curve length")
        for i in range(0, len(nums), 3):
            low, high = (40, 75) if i == 12 else ((20, 46) if i % 6 else (30, 68))
            a, b, c = nums[i:i+3]
            if not low <= a <= b-2 <= c-4 <= high-4:
                raise ValueError("Invalid curve limits or spacing")
    return value


def read(path):
    return path.read_text(encoding="ascii").strip()


def unique(items):
    items = list(items)
    if len(items) != 1:
        raise OSError("Missing or ambiguous sensor device")
    return items[0]


def sleep_clock():
    return time.clock_gettime(time.CLOCK_BOOTTIME) - time.monotonic()


class Hardware:
    def __init__(self):
        for field, expected in {"sys_vendor": "Alienware", "board_name": "07HV66",
                                "product_name": "Alienware Aurora R6", "bios_version": "1.0.23"}.items():
            if read(Path("/sys/class/dmi/id") / field) != expected:
                raise OSError("Unsupported hardware or firmware")
        self.dev = unique(Path("/sys/bus/wmi/devices").glob(GUID + "-*"))
        if (self.dev / "driver").resolve().name != "aurora-r6-hwmon":
            raise OSError("Unsupported WMI binding")
        self.hwmon = unique((self.dev / "hwmon").glob("hwmon*"))
        if read(self.hwmon / "name") != "aurora_r6":
            raise OSError("Missing R6 hwmon")
        self.package = unique(p.parent for p in Path("/sys/class/hwmon").glob("hwmon*/name")
                              if read(p) == "coretemp")
        self.control = self.dev / "chassis_control"

    def write(self, command):
        if command != "keep":
            validate(command)
        command = " ".join(command.split()[:13])
        payload = (command + "\n").encode("ascii")
        fd = os.open(self.control, os.O_WRONLY | os.O_NOFOLLOW | os.O_CLOEXEC)
        try:
            if os.write(fd, payload) != len(payload):
                raise OSError("Incomplete controller write")
        finally:
            os.close(fd)

    def thermal(self):
        package = int(read(self.package / "temp1_input"))
        critical = int(read(self.package / "temp1_crit"))
        cpu, case = (int(read(self.hwmon / f"temp{i}_input")) for i in (1, 2))
        if not (0 < package <= 125000 and 65000 <= critical <= 125000
                and 0 < cpu < 75000 and 0 < case < 60000):
            raise OSError("Temperature outside driver operating envelope")
        return package, critical, cpu, case

    def lighting(self, cmd):
        if not re.fullmatch(r"rgb [1247] [0-9a-fA-F]{6}", cmd):
            raise ValueError("Invalid lighting request")
        now = time.monotonic()
        if now < getattr(self, "next_light", 0):
            raise ValueError("Wait a moment before changing color again")
        self.next_light = now + .040
        payload = (cmd[4:] + "\n").encode("ascii")
        fd = os.open(self.dev / "alienfx", os.O_WRONLY | os.O_NOFOLLOW | os.O_CLOEXEC)
        try:
            if os.write(fd, payload) != len(payload):
                raise OSError("Incomplete lighting write")
        finally:
            os.close(fd)

        # Leave at least four times the WMI call duration free for cooling.
        finished = time.monotonic()
        delay = max(40, int((finished - now) * 4000))
        self.next_light = finished + delay / 1000
        return delay + 5

    def snapshot(self):
        raw = read(self.dev / "cooling_snapshot")
        if not re.fullmatch(r"80=00 81=.. 82=.. 36=ff 37=.. 38=..", raw):
            raise OSError("Unexpected CPU channel or invalid register data")
        vals = [int(field[3:], 16) for field in raw.split()]
        rpm = [int(read(self.hwmon / f"fan{i}_input")) for i in (1, 2, 3)]
        return read(self.control), vals[1:3], vals[4:], rpm


class Controller:
    def __init__(self, hw, path=STATE):
        self.hw, self.path = hw, path
        self.mode, self.curve, self.error = "auto", DEFAULT, ""
        self.hot = False
        self.offset = sleep_clock()
        self.active = "auto"
        self.restore()

    def save(self):
        tmp = self.path.with_suffix(".tmp")
        with tmp.open("w") as out:
            json.dump({"mode": self.mode, "curve": self.curve}, out)
            out.flush()
            os.fsync(out.fileno())
        tmp.replace(self.path)

    def restore(self):
        try:
            saved = json.loads(self.path.read_text())
            mode = validate(saved["mode"])
            curve = validate(saved["curve"])
            if not curve.startswith("curve ") or (mode.startswith("curve ") and curve != mode):
                raise ValueError("Invalid saved configuration")
            self.curve = curve
        except FileNotFoundError:
            mode = "auto"
        except (OSError, KeyError, ValueError, TypeError):
            self.fallback("Invalid saved settings")
            return
        self.apply(mode, persist=False)

    def release(self):
        self.hw.write("auto")
        active, regs, _, _ = self.hw.snapshot()
        if active != "auto" or regs != [0, 0]:
            raise OSError("Firmware restoration unconfirmed")
        self.mode = self.active = "auto"
        self.hot = False

    def fallback(self, why):
        logging.error("Cooling fallback: %s", why)
        self.error = str(why)
        self.mode, self.active = "auto", "unknown"
        try:
            self.release()
        except (OSError, ValueError):
            self.error += " — automatic mode unconfirmed"
            logging.exception("Automatic mode unconfirmed")

    def demand(self):
        package, critical, cpu, case = self.hw.thermal()
        margin = 15000 if self.hot else 10000
        self.hot = package >= critical-margin
        return MAX if self.hot else self.mode

    def verify(self, effective, spinup=False):
        name, regs, pwm, rpm = self.hw.snapshot()
        kind, *args = effective.split()
        if name != kind or regs != [224, 224] or not 4500 <= rpm[0] <= 30000:
            raise OSError("Controller readback failed")
        if not all(p in PWM.values() for p in pwm):
            raise OSError("Unsupported duty readback")
        if kind == "curve":
            if len(args) == 6 and pwm[0] != pwm[1]:
                raise OSError("Curve duty mismatch")
        else:
            target = [PWM[int(v)] for v in args]
            if kind == "fixed":
                target *= 2
            if spinup:
                target = [max(p, 153) for p in target]
            if pwm != target:
                _, _, cpu, case = self.hw.thermal()
                if pwm != [255, 255] or (cpu <= 66000 and case <= 44000):
                    raise OSError("Duty readback failed")
        if not spinup and not all(200 <= n <= 30000 for n in rpm[1:]):
            raise OSError("Fan rotation unconfirmed")
        self.active = effective

    def apply(self, cmd, persist=True):
        validate(cmd)
        try:
            if cmd == "auto":
                self.release()
            else:
                self.mode = cmd
                effective = self.demand()
                self.hw.write(effective)
                if self.active == "auto":
                    self.verify(effective, spinup=True)
                # Allow spin-up, sensor cache expiry and the first watchdog polls.
                # This is a verification interval, never the duration of a mode.
                end = time.monotonic() + 6.3
                while time.monotonic() < end:
                    time.sleep(.7)
                    new = self.demand()
                    self.hw.write("keep" if effective == new else new)
                    effective = new
                self.verify(effective)
                if cmd.startswith("curve "):
                    self.curve = cmd
            if persist:
                self.save()
            self.error = ""
            logging.info("Verified selection %s, effective %s", cmd, self.active)
        except (OSError, ValueError) as exc:
            self.fallback(exc)

    def tick(self):
        try:
            offset = sleep_clock()
            resumed = offset - self.offset > .25
            self.offset = offset
            if self.mode == "auto":
                return
            if resumed:
                self.apply(self.mode, persist=False)
                return
            effective = self.demand()
            self.hw.write("keep" if effective == self.active else effective)
            self.verify(effective)
        except (OSError, ValueError) as exc:
            self.fallback(exc)

    def status(self):
        live, regs, pwm, rpm = self.hw.snapshot()
        if self.active == "unknown" or live != self.active.split()[0] or regs != (
                [0, 0] if live == "auto" else [224, 224]):
            raise OSError("Active cooling mode unconfirmed")
        return dict(mode=self.mode, effective=self.active, curve=self.curve,
                    pwm=pwm, rpm=rpm, error=self.error,
                    override=self.hot or (live in ("fixed", "manual") and
                        pwm == [255,255] and self.active not in (MAX, "manual 100 100")))


def gpu_status(mode):
    fields = mode.split()
    request = " ".join(fields[13:]) if len(fields) == 16 else "auto"
    try:
        with socket.socket(socket.AF_UNIX) as client:
            client.settimeout(.45)
            client.connect("/run/aurora-gpu/control")
            client.sendall(request.encode())
            return client.recv(96).decode() or "GPU unavailable"
    except OSError:
        return "GPU unavailable"


def notify(message):
    address = os.environ.get("NOTIFY_SOCKET")
    if address:
        with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as sock:
            sock.sendto(message.encode(), address.replace("@", "\0", 1) if address.startswith("@") else address)


def request(conn, uid):
    peer = conn.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, struct.calcsize("3i"))
    if struct.unpack("3i", peer)[1] != uid:
        raise ValueError("Unauthorized account")
    data = b""
    deadline = time.monotonic() + .25
    while len(data) < 65 and b"\n" not in data:
        conn.settimeout(max(.001, deadline - time.monotonic()))
        block = conn.recv(65-len(data))
        if not block:
            break
        data += block
        if time.monotonic() > deadline:
            raise ValueError("Request timeout")
    if len(data) > 64 or not data.endswith(b"\n"):
        raise ValueError("Invalid request framing")
    cmd = data[:-1].decode("ascii")
    return cmd if cmd == "status" or cmd.startswith("rgb ") else validate(cmd)


def serve():
    logging.basicConfig(level=logging.INFO)
    uid = int(read(Path("/etc/aurora-r6.uid")))
    if uid <= 0 or os.environ.get("LISTEN_PID") != str(os.getpid()) or os.environ.get("LISTEN_FDS") != "1":
        raise RuntimeError("Requires the system socket and a non-root owner")
    listener = socket.socket(fileno=3)
    stopped = False

    def stop(*_):
        nonlocal stopped
        stopped = True

    signal.signal(signal.SIGTERM, stop)
    controller = Controller(Hardware())
    gpu = gpu_status(controller.mode)
    notify("READY=1")
    try:
        deadline = time.monotonic()
        while not stopped:
            now = time.monotonic()
            if now >= deadline:
                controller.tick()
                gpu = gpu_status(controller.mode)
                notify("WATCHDOG=1")
                deadline = time.monotonic() + 1
            listener.settimeout(max(.001, deadline-time.monotonic()))
            try:
                conn, _ = listener.accept()
            except TimeoutError:
                continue
            with conn:
                try:
                    cmd = request(conn, uid)
                    if cmd.startswith("rgb "):
                        delay = controller.hw.lighting(cmd)
                        response = {"sent": cmd, "interval_ms": delay}
                    else:
                        if cmd != "status":
                            controller.apply(cmd)
                            gpu = gpu_status(controller.mode)
                        response = controller.status()
                        response["gpu"] = gpu
                except (ValueError, OSError) as exc:
                    response = {"error": str(exc)}
                try:
                    conn.settimeout(.2)
                    conn.sendall(json.dumps(response).encode()+b"\n")
                except OSError:
                    pass
    finally:
        gpu_status('auto')
        controller.release()


if __name__ == "__main__":
    serve()
