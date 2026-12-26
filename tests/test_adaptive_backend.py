import tempfile
import unittest

from pathlib import Path
from unittest.mock import Mock, patch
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

    def test_conservative_startup(self):
        self.assertEqual(
            self.c.demand(), "manual 100 100"
        )

    def test_idle_reduction(self):
        for _ in range(41):
            result = self.c.demand()

        self.assertEqual(result, "manual 45 45")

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
            "manual 75 75",
            "manual 100 100"
        ])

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

        for _ in range(9):
            self.assertEqual(
                self.c.demand(), "manual 100 100"
            )

        self.assertEqual(
            self.c.demand(), "manual 75 75"
        )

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
