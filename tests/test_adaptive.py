import unittest
from itertools import count

from backend.adaptive import AdaptiveCooling


class AdaptiveCoolingTests(unittest.TestCase):

    def test_targets(self):
        for target in (38, 45, 50, 60):
            self.assertEqual(
                AdaptiveCooling(target).target, target
            )

    def test_invalid_targets(self):
        for target in (0, 20, 61, 100, None, 45.5):
            with self.assertRaises(ValueError):
                AdaptiveCooling(target)

    def test_cooling_reduction(self):
        controller = AdaptiveCooling(45, clock=count().__next__)

        for _ in range(30):
            duty = controller.update(35)

        self.assertEqual(duty, 45)

    def test_temperature_increase(self):
        controller = AdaptiveCooling(45, clock=count().__next__)

        for _ in range(30):
            controller.update(35)

        duties = [
            controller.update(49)
            for _ in range(4)
        ]

        self.assertEqual(
            duties, [50, 60, 75, 100]
        )

    def test_emergency_cooling(self):
        controller = AdaptiveCooling(45, clock=count().__next__)
        self.assertEqual(controller.update(68), 100)

    def test_stable_temperature(self):
        controller = AdaptiveCooling(45, clock=count().__next__)

        for _ in range(30):
            self.assertEqual(controller.update(45), 60)

    def test_gradual_recovery(self):
        controller = AdaptiveCooling(45, clock=count().__next__)
        controller.update(68)

        for _ in range(10):
            self.assertEqual(controller.update(43), 100)

        self.assertEqual(controller.update(43), 75)

        for _ in range(30):
            duty = controller.update(43)

        self.assertEqual(duty, 45)

    def test_invalid_temperature(self):
        controller = AdaptiveCooling(45, clock=count().__next__)

        for temperature in (
            0, -10, 126,
            float("nan"), float("inf")
        ):
            with self.assertRaises(ValueError):
                controller.update(temperature)


if __name__ == "__main__":
    unittest.main()
