import tempfile
import unittest

from pathlib import Path
from unittest.mock import Mock, call, patch
from itertools import count

from backend import aurorad as svc


class AdaptiveBackendTests(unittest.TestCase):

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)

        self.hw = Mock()
        self.hw.snapshot.return_value = (
            "auto", [0, 0], [], []
        )

        self.hw.thermal.return_value = (
            35000, 100000, 37000, 29000
        )

        self.c = svc.Controller(
            self.hw, Path(tmp.name) / "mode.json"
        )

        self.c.mode = "adaptive 45"

        clock = count()
        original = svc.AdaptiveCooling

        timer = patch.object(
            svc, "AdaptiveCooling",
            side_effect=lambda target: original(
                target, clock=clock.__next__
            )
        )

        timer.start()
        self.addCleanup(timer.stop)

    def test_command_validation(self):
        for target in (38, 45, 50, 60):
            cmd = f"adaptive {target}"
            self.assertEqual(svc.validate(cmd), cmd)

        for cmd in (
            "adaptive 37",
            "adaptive 61",
            "adaptive -1",
            "adaptive 45.5",
            "adaptive 45;auto"
        ):
            with self.assertRaises(ValueError):
                svc.validate(cmd)

    def test_cool_startup_uses_sensors(self):
        self.assertEqual(self.c.demand(), "manual 45 45")
        self.assertEqual(self.c.adaptive_temperature, 37)

    def test_takeover_verifies_spinup_then_cool_duty(self):
        self.hw.write.reset_mock()
        self.hw.snapshot.side_effect = [
            ("manual", [224, 224], [153, 153], [5300, 0, 0]),
            ("manual", [224, 224], [115, 115], [5300, 950, 980]),
        ]
        with patch.object(svc.time, "monotonic", side_effect=[0, 1, 7]), \
                patch.object(svc.time, "sleep"):
            self.c.apply("adaptive 45")
        self.assertEqual(self.c.error, "")
        self.assertEqual(self.c.active, "manual 45 45")
        self.assertEqual(self.hw.write.call_args_list,
                         [call("manual 45 45"), call("keep")])

    def test_warm_startup_uses_hotter_cpu_reading(self):
        self.hw.thermal.return_value = (53000, 100000, 40000, 29000)
        self.assertEqual(self.c.demand(), "manual 75 75")
        self.hw.thermal.return_value = (40000, 100000, 58000, 29000)
        self.assertEqual(self.c.demand(), "manual 100 100")
        self.assertEqual(self.c.adaptive_temperature, 58)

    def test_cpu_temperature_increase(self):
        for _ in range(41):
            self.c.demand()

        self.hw.thermal.return_value = (
            49000, 100000, 49000, 29000
        )

        results = [
            self.c.demand() for _ in range(4)
        ]

        self.assertEqual(results, [
            "manual 50 50",
            "manual 60 60",
            "manual 60 60",
            "manual 60 60"
        ])

    def test_case_floor_and_release(self):
        for case, duty in [(37,45), (38,60), (42,75), (46,100), (45,100),
                           (44,75), (41,75), (40,60), (36,45)]:
            self.hw.thermal.return_value = (35000, 100000, 37000, case * 1000)
            self.assertEqual(self.c.demand(), f"manual {duty} {duty}")
            self.assertEqual(self.c.adaptive_duty, 45)

    def test_cool_cpu_with_warm_nvme_and_recovery(self):
        self.hw.thermal.return_value = (41000, 100000, 42000, 29000)
        self.c.storage = svc.StorageCooling(dict(
            fans=["max", "max"], steps=[40, 45, 50, 60, 65, 66, 67]
        ))
        for temp, duty in [(61.85, 75), (65, 100), (64, 100), (63, 75),
                           (58, 50), (48, 45)]:
            self.c.storage.deadline = 0
            with patch.object(svc, "storage_samples", return_value={
                    "slot": ({"temp1": temp}, 70)}):
                self.assertEqual(self.c.demand(), f"manual {duty} {duty}")
            self.assertEqual(self.c.adaptive_duty, 45)

    def test_quiet_baseline_in_adaptive_and_curve_modes(self):
        saved = "curve 49 59 68 38 42 46 51 59 68 38 42 46"
        self.c.storage = svc.StorageCooling(dict(
            fans=["max", "max"], steps=[40, 45, 50, 60, 65, 66, 67],
            automatic_steps={"slot": [40, 45, 63, 64, 65, 66, 67]}
        ))
        for mode in ("adaptive 50", saved):
            self.c.mode = mode
            for temp, duty in [(61.85, 45), (63, 50), (64, 75), (65, 100),
                               (64, 100), (63, 75), (62, 50), (61, 45)]:
                self.c.storage.deadline = 0
                with patch.object(svc, "storage_samples", return_value={
                        "slot": ({"temp1": temp}, 69.85)}):
                    cmd = self.c.demand()
                if mode == saved:
                    count = {45: 0, 50: 1, 75: 2, 100: 3}[duty]
                    self.assertEqual(cmd.split()[1:1+count], ["30", "32", "34"][:count])
                    self.assertEqual(cmd == saved, duty == 45)
                else:
                    self.assertEqual(cmd, f"manual {duty} {duty}")
        for mode in ("fixed 45", "manual 45 45"):
            self.c.mode = mode
            with patch.object(svc, "storage_samples", return_value={
                    "slot": ({"temp1": 61}, 69.85)}):
                self.assertEqual(self.c.demand(), "manual 75 75")

    def test_status_distinguishes_cpu_demand_from_storage_floor(self):
        self.c.storage = Mock()
        self.c.storage.poll.return_value = [65, 65]
        self.c.storage.temperatures = {"NVMe slot/temp1": 61.85}
        self.hw.snapshot.return_value = (
            "manual", [224, 224], [191, 191], [5300, 1490, 1560]
        )
        self.c.tick()
        status = self.c.status()
        self.assertEqual(status["adaptive_duty"], 45)
        self.assertEqual(status["effective"], "manual 75 75")
        self.assertEqual(status["temperatures"], self.c.storage.temperatures)

    def test_storage_priority(self):
        self.c.storage = Mock()
        self.c.storage.poll.return_value = [65, 50]

        for _ in range(41):
            result = self.c.demand()

        self.assertEqual(result, "manual 75 50")

    def test_storage_demand_reduction(self):
        self.c.storage = Mock()
        self.c.storage.poll.return_value = [65, 65]

        for _ in range(41):
            result = self.c.demand()

        self.assertEqual(result, "manual 75 75")

        self.c.storage.poll.return_value = [50, 50]

        self.assertEqual(
            self.c.demand(), "manual 50 50"
        )

    def test_system_priority(self):
        self.c.system = Mock()
        self.c.system.poll.return_value = 75

        for _ in range(41):
            result = self.c.demand()

        self.assertEqual(result, "manual 75 75")

    def test_emergency_priority(self):
        self.hw.thermal.return_value = (
            95000, 100000, 70000, 35000
        )

        self.assertEqual(self.c.demand(), svc.MAX)

    def test_emergency_recovery(self):
        for _ in range(41):
            result = self.c.demand()

        self.assertEqual(result, "manual 45 45")

        self.hw.thermal.return_value = (
            95000, 100000, 70000, 35000
        )

        self.assertEqual(self.c.demand(), svc.MAX)
        self.assertEqual(self.c.adaptive_duty, 100)
        self.assertEqual(self.c.minimum, [100, 100])
        self.assertEqual(self.c.adaptive_temperature, 95)

        self.hw.thermal.return_value = (
            87000, 100000, 65000, 35000
        )

        self.assertEqual(self.c.demand(), svc.MAX)

        self.hw.thermal.return_value = (
            35000, 100000, 37000, 29000
        )

        self.assertEqual(
            self.c.demand(), "manual 100 100"
        )

        for duty in [75, 60, 50, 50, 50, 45]:
            self.assertEqual(self.c.demand(), f"manual {duty} {duty}")

    def test_package_margin_takes_priority_over_high_target(self):
        self.c.mode = "adaptive 60"
        self.hw.thermal.return_value = (55000, 65000, 39000, 29000)
        self.assertEqual(self.c.demand(), svc.MAX)
        self.assertEqual(self.c.adaptive_duty, 100)
        self.hw.thermal.return_value = (50000, 65000, 39000, 29000)
        self.assertEqual(self.c.demand(), svc.MAX)

    def test_firmware_recovery(self):
        self.c.demand()
        self.c.release()

        self.assertEqual(self.c.mode, "auto")
        self.assertIsNone(self.c.adaptive)
        self.assertEqual(self.c.minimum, [45, 45])

    def test_sensor_failure(self):
        self.c.storage = Mock()
        self.c.storage.poll.side_effect = OSError(
            "NVMe sensor disappeared"
        )

        self.c.tick()

        self.assertEqual(self.c.mode, "auto")
        self.assertIn("NVMe", self.c.error)


if __name__ == "__main__":
    unittest.main()
