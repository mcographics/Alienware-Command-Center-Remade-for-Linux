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

    def test_initial_demand_follows_temperature(self):
        for temperature, duty in [(35, 45), (44, 45), (45, 50), (47, 50),
                                  (48, 60), (52, 75), (56, 75), (57, 100)]:
            with self.subTest(temperature=temperature):
                self.assertEqual(AdaptiveCooling(45).update(temperature), duty)

    def test_temperature_increase(self):
        controller = AdaptiveCooling(45, clock=count().__next__)

        self.assertEqual(controller.update(35), 45)
        self.assertEqual([controller.update(53) for _ in range(4)],
                         [50, 60, 75, 75])

    def test_emergency_cooling(self):
        for target, temp in [(38, 50), (45, 57), (60, 68)]:
            controller = AdaptiveCooling(target, clock=lambda: 0)
            self.assertEqual(controller.update(35), 45)
            self.assertEqual(controller.update(temp), 100)

    def test_stable_temperature(self):
        for temperature, duty in [(45, 50), (47, 50), (49, 60), (54, 75)]:
            controller = AdaptiveCooling(45, clock=count().__next__)
            controller.update(35)
            for _ in range(30):
                result = controller.update(temperature)
                self.assertLessEqual(result, duty)
            self.assertEqual(result, duty)

    def test_gradual_recovery(self):
        controller = AdaptiveCooling(45, clock=count().__next__)
        controller.update(68)

        self.assertEqual([controller.update(42) for _ in range(7)],
                         [100, 75, 60, 50, 50, 50, 45])

    def test_recovery_near_target_does_not_require_undershoot(self):
        controller = AdaptiveCooling(45, clock=count().__next__)
        controller.update(68)
        for temp in [45, 46, 44] * 5:
            duty = controller.update(temp)
        self.assertEqual(duty, 50)

    def test_hysteresis_blocks_chatter_and_intermittent_cooling(self):
        controller = AdaptiveCooling(45, clock=count().__next__)
        self.assertEqual(controller.update(48), 60)
        for temp in [47, 46, 46, 47] * 4:
            self.assertEqual(controller.update(temp), 60)
        self.assertEqual([controller.update(46) for _ in range(4)], [60, 60, 60, 50])

    def test_ramp_uses_elapsed_time_and_resets_after_sampling_gaps(self):
        times = iter([0, .1, .7, 1, 1.1, 2, 3, 10, 9, 10])
        controller = AdaptiveCooling(45, clock=times.__next__)
        self.assertEqual(controller.update(35), 45)
        self.assertEqual([controller.update(54) for _ in range(5)],
                         [45, 45, 50, 50, 60])
        self.assertEqual([controller.update(35) for _ in range(4)],
                         [60, 60, 60, 50])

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
