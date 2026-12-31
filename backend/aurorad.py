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
import importlib.util

_spec = importlib.util.spec_from_file_location(
    "aurora_adaptive",
    Path(__file__).resolve().with_name("adaptive.py")
)
_adaptive = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_adaptive)
AdaptiveCooling = _adaptive.AdaptiveCooling

GUID = "A70591CE-A997-11DA-B012-B622A1EF5492"
DEFAULT = "curve 51 59 68 38 42 46"
PWM = {45: 115, 50: 128, 60: 153, 75: 191, 100: 255}
STATE = Path("/var/lib/aurora-r6/mode.json")
MAX = "fixed 100"


def validate(value):
    if isinstance(value, str) and re.fullmatch(
            r"adaptive (3[89]|[45][0-9]|60)", value):
        return value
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


def storage_samples(root=Path("/sys/class/nvme")):
    samples = {}
    for dev in root.glob("nvme[0-9]*"):
        hw = unique(dev.glob("hwmon*"))
        alarm = hw / "temp1_alarm"
        if read(dev / "state") != "live" or (alarm.exists() and int(read(alarm))):
            raise OSError(f"{dev.name} unavailable or temperature alarm")
        inputs = set(hw.glob("temp*_input")) | {hw / "temp1_input"}
        values = {p.stem.split("_")[0]: int(read(p))/1000 for p in inputs}
        if not all(0 < t <= 150 for t in values.values()):
            raise ValueError("Invalid NVMe temperature")
        limits = [int(read(hw / f"temp1_{key}"))/1000 for key in ("max", "crit")
                  if (hw / f"temp1_{key}").exists()]
        samples[read(dev / "address")] = (values, min([70] + [x for x in limits if x > 0]))
    return samples


def sensor_level(temp, steps, old, hysteresis):
    """Raise immediately, release one step at a time after hysteresis."""
    level = sum(temp >= step for step in steps)
    if level < old:
        return old - int(temp <= steps[old-1] - hysteresis)
    return level


def valid_storage_steps(steps):
    return (isinstance(steps, list) and len(steps) == 7 and
            all(type(x) is int and 1 <= x <= 70 for x in steps) and
            sorted(set(steps)) == steps)


class StorageCooling:
    """Opt-in, per-slot or aggregate cooling. Never takes ownership from firmware."""
    def __init__(self, config):
        self.temperatures = {}
        self.sources = config.get("fans", ["off", "off"])
        self.steps = config.get("steps", [40, 45, 50, 55, 60, 65, 70])
        self.automatic_steps = config.get("automatic_steps", {})
        self.hyst = config.get("hysteresis", 2)
        if (not isinstance(self.sources, list) or len(self.sources) != 2 or
                not all(isinstance(s, str) and s for s in self.sources) or
                not valid_storage_steps(self.steps) or
                not isinstance(self.automatic_steps, dict) or
                not all(isinstance(slot, str) and slot and valid_storage_steps(steps)
                        and steps[4:] == self.steps[4:]
                        for slot, steps in self.automatic_steps.items()) or
                type(self.hyst) is not int or not 0 <= self.hyst <= 10):
            raise ValueError("Invalid storage cooling settings")
        self.levels = {}
        self.deadline = 0
        self.automatic = None

    def update(self, samples, *, automatic=False):
        # Each channel releases its own demand. A warm drive must not
        # inherit the elevated level of a different drive that cooled down.
        levels = {}
        for slot, (values, limit) in samples.items():
            steps = self.automatic_steps.get(slot, self.steps) if automatic else self.steps
            shift = max(0, steps[-1] - limit)
            for key, temp in values.items():
                old = self.levels.get((slot, key), 0)
                levels[slot, key] = sensor_level(temp + shift, steps, old, self.hyst)
        if not levels or self.levels.keys() - levels.keys():
            raise OSError("NVMe sensor disappeared")
        self.levels = levels
        self.temperatures = {f"NVMe {slot}/{key}": temp for slot, (values, _) in samples.items()
                             for key, temp in values.items()}
        duties = [25, 25]
        for fan, source in enumerate(self.sources):
            if source == "off":
                continue
            assigned = [level for (slot, key), level in levels.items()
                        if source in ("max", slot, f"{slot}/{key}")]
            if not assigned:
                raise OSError("Assigned NVMe sensor unavailable")
            duties[fan] = (25, 30, 40, 50, 65, 80, 90, 100)[max(assigned)]
        return duties

    def poll(self, *, automatic=False):
        now = time.monotonic()
        if now >= self.deadline or self.automatic != automatic:
            self.duties = self.update(storage_samples(), automatic=automatic)
            self.automatic = automatic
            self.deadline = now + 2
        return self.duties


# Chassis demand thresholds in Celsius for 60%, 75% and 100%.
SYSTEM_STEPS = {
    "coretemp": (65, 75, 85),
    "drivetemp": (40, 45, 50),
    "acpitz": (45, 55, 65),
    "iwlwifi": (60, 70, 80),
    "GPU": (60, 70, 80),
    "aurora_r6": (),  # Report only. The kernel already enforces the selected per-fan curves.
    "memory": (55, 65, 75),
    "other": (60, 70, 80),
}


def system_samples(root=Path("/sys/class/hwmon")):
    samples = {}
    for hw in root.glob("hwmon*"):
        name = read(hw / "name")
        if name == "nvme":  # Already covered by storage_samples and its per-drive limits.
            continue
        kind = name.split("_")[0] if name.startswith("iwlwifi_") else name
        if kind in ("jc42", "spd5118", "ts5111"):
            kind = "memory"
        for path in hw.glob("temp*_input"):
            channel = path.name.split("_")[0]
            prefix = hw / channel
            label = hw / (channel + "_label")
            key = f"{name} {hw.name} {read(label) if label.exists() else channel} ({channel})"
            temp = int(read(path)) / 1000
            steps = SYSTEM_STEPS.get(kind, SYSTEM_STEPS["other"])
            if not steps:
                samples[key] = (temp, steps)
                continue
            limits = []
            for suffix in ("_max", "_crit", "_emergency"):
                field = prefix.with_name(channel + suffix)
                if field.exists():
                    value = int(read(field)) / 1000
                    if value > 0:
                        limits.append(value)
            shift = max(0, steps[-1] - min(limits, default=steps[-1]))
            samples[key] = (temp, tuple(t - shift for t in steps))
    gpu = gpu_request("temperature")
    if not gpu.isdecimal():
        raise OSError("GPU temperature unavailable")
    samples["GPU"] = (int(gpu), SYSTEM_STEPS["GPU"])
    return samples


class SystemCooling:
    def __init__(self, hysteresis):
        self.hysteresis = hysteresis
        self.levels = {}
        self.temperatures = {}
        self.deadline = 0

    def update(self, samples):
        missing = self.levels.keys() - samples.keys()
        if missing or not samples:
            raise OSError("Missing system sensors: " + ", ".join(sorted(missing)))
        levels = {}
        for key, (temp, steps) in samples.items():
            if not 0 < temp <= 150:
                raise OSError(f"Invalid temperature at {key}")
            levels[key] = sensor_level(temp, steps, self.levels.get(key, 0), self.hysteresis)
        self.levels = levels
        self.temperatures = {k: v[0] for k, v in samples.items()}
        return (45, 60, 75, 100)[max(levels.values())]

    def poll(self):
        now = time.monotonic()
        if now >= self.deadline:
            self.duty = self.update(system_samples())
            self.deadline = now + 2
        return self.duty


def raised_mode(mode, duties, cpu, case, gpu=0):
    """Lower only curve thresholds, leaving the kernel's faster thermal loop intact."""
    kind, *fields = mode.split()
    floors = [next(p for p in PWM if p >= max(d, gpu)) for d in duties]
    if kind == "auto" or max(floors) == 45:
        return mode
    if kind != "curve":
        a, b = (int(fields[0]), int(fields[-1]))
        if a >= floors[0] and b >= floors[1]:
            return mode
        return f"manual {max(a, floors[0])} {max(b, floors[1])}"
    nodes = list(map(int, fields[:12]))
    if len(nodes) == 6:
        nodes *= 2
    for i, floor in enumerate(floors):
        # Curve levels are 45/60/75/100. Use the minimum legal thresholds.
        count = sum(floor > p for p in (45, 60, 75))
        if count and cpu < (28+2*count)*1000 and case < (18+2*count)*1000:
            return MAX
        for j in range(count):
            nodes[6*i+j] = 30+2*j
            nodes[6*i+3+j] = 20+2*j
    return validate("curve " + " ".join(map(str, nodes)))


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
                and 0 < cpu <= 125000 and 0 < case <= 125000):
            raise OSError("Invalid CPU or case temperature reading")
        if case >= 60000:
            raise OSError(f"Case {case/1000:g} °C at cutoff. Retry below 60 °C.")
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
        self.minimum = [45, 45]
        self.adaptive = None
        self.adaptive_temperature = None
        self.adaptive_duty = None
        self.storage = self.system = None
        settings = Path("/etc/aurora-r6-nvme.json")
        if isinstance(hw, Hardware) and settings.exists():
            try:
                config = json.loads(settings.read_text())
                if not isinstance(config, dict):
                    raise ValueError("Expected storage settings object")
                cooling = StorageCooling(config)
                if cooling.sources != ["off", "off"]:
                    self.storage = cooling
                if config.get("system") is True:
                    self.system = SystemCooling(cooling.hyst)
                    # The NVIDIA service starts concurrently at boot.
                    for _ in range(20):
                        if gpu_request("temperature").isdecimal():
                            break
                        time.sleep(.15)
            except (ValueError, OSError) as exc:
                self.fallback(exc)
                return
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
        self.adaptive = None
        self.adaptive_temperature = None
        self.adaptive_duty = None
        self.minimum = [45, 45]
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
        if self.mode.startswith("adaptive "):
            if self.adaptive is None:
                self.adaptive = AdaptiveCooling(int(self.mode.split()[1]))
                self.case_level = 0

            self.adaptive_temperature = max(package, cpu) / 1000
            self.adaptive_duty = self.adaptive.update(self.adaptive_temperature, emergency=self.hot)
            if self.hot:
                self.minimum = [100, 100]
                return MAX

            # Adaptive uses manual commands, so apply the default case
            # curve here as well as the kernel's independent hard cutoff.
            self.case_level = sensor_level(case / 1000, (38, 42, 46), self.case_level, 2)
            case_duty = (45, 60, 75, 100)[self.case_level]
            storage = self.storage.poll(automatic=True) if self.storage else [45, 45]
            system = self.system.poll() if self.system else 45

            self.minimum = [
                next(level for level in PWM
                     if level >= max(self.adaptive_duty, case_duty, storage[i], system))
                for i in range(2)
            ]

            return f"manual {self.minimum[0]} {self.minimum[1]}"

        if self.hot:
            return MAX
        if not self.storage and not self.system:
            return self.mode
        gpu = 0
        if len(self.mode.split()) == 16:
            match = re.search(r"target (45|60|75|100)%", gpu_status(self.mode))
            if not match:
                raise OSError("Assigned GPU unavailable")
            gpu = int(match[1])
        curve = self.mode.startswith("curve ")
        duties = self.storage.poll(automatic=curve) if self.storage else [45, 45]
        if self.system and curve:
            gpu = max(gpu, self.system.poll())
        self.minimum = [max(d, gpu) for d in duties]
        return raised_mode(self.mode, duties, cpu, case, gpu)

    def verify(self, effective, spinup=False):
        name, regs, pwm, rpm = self.hw.snapshot()
        kind, *args = effective.split()
        if name != kind or regs != [224, 224] or not 4500 <= rpm[0] <= 30000:
            raise OSError("Controller readback failed")
        if not all(p in PWM.values() for p in pwm):
            raise OSError("Unsupported duty readback")
        if any(p < PWM[next(level for level in PWM if level >= duty)]
               for p, duty in zip(pwm, self.minimum)):
            raise OSError("Cooling floor not confirmed")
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
                self.adaptive = None
                self.adaptive_temperature = None
                self.adaptive_duty = None
                self.minimum = [45, 45]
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
                if self.storage:
                    self.storage.deadline = 0
                if self.system:
                    self.system.deadline = 0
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
        readings = {}
        if self.mode.startswith(("curve ", "adaptive ")) and not self.hot:
            if self.system:
                readings.update(self.system.temperatures)
            if self.storage:
                readings.update(self.storage.temperatures)
        return dict(mode=self.mode, effective=self.active, curve=self.curve,
                    temperatures=readings,
                    pwm=pwm, rpm=rpm, error=self.error,
                    adaptive_target=(
                        self.adaptive.target if self.adaptive else None),
                    adaptive_temperature=self.adaptive_temperature,
                    adaptive_duty=self.adaptive_duty,
                    cooling_minimum=self.minimum,
                    override=self.hot or (live in ("fixed", "manual") and
                        pwm == [255,255] and self.active not in (MAX, "manual 100 100")))


def gpu_status(mode):
    fields = mode.split()
    return gpu_request(" ".join(fields[13:]) if len(fields) == 16 else "auto")


def gpu_request(request):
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
