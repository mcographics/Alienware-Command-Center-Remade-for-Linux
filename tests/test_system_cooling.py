import unittest
from unittest.mock import Mock, patch

from backend import aurorad as svc


class SystemCoolingTests(unittest.TestCase):
    def test_every_class_can_raise_both_fans(self):
        for kind, steps in svc.SYSTEM_STEPS.items():
            if not steps:
                continue
            cooling = svc.SystemCooling(2)
            for temp, expected in [(steps[0]-1,45), (steps[0],60), (steps[1],75),
                                   (steps[2],100), (steps[2]-1,100), (steps[2]-2,75)]:
                self.assertEqual(cooling.update({kind: (temp, steps)}), expected)

    def test_competing_sources(self):
        c = svc.Controller.__new__(svc.Controller)
        c.hw = Mock()
        c.hw.thermal.return_value = (43000,100000,44000,28000)
        c.hot = False
        c.mode = svc.DEFAULT
        c.system = svc.SystemCooling(2)
        c.storage = Mock()
        c.storage.poll.return_value = [60,75]
        for cpu, gpu, disk, want in [(45,72,35,[75,75]), (81,45,30,[100,100]),
                                     (45,45,50,[100,100]), (45,45,30,[60,75])]:
            c.system = svc.SystemCooling(2)
            with patch.object(svc, 'system_samples', return_value={
                    'GPU': (gpu,(60,70,80)), 'CPU': (cpu,(60,70,80)), 'SATA': (disk,(40,45,50))}):
                effective = c.demand()
                self.assertEqual(c.minimum, want)
                self.assertEqual(svc.validate(effective), effective)
        c.hw.thermal.return_value = (93000,100000,44000,28000)
        self.assertEqual(c.demand(), svc.MAX)

    def test_missing_and_bad_channels(self):
        policy = svc.SystemCooling(2)
        policy.update({'GPU': (50,(60,70,80))})
        with self.assertRaises(OSError):
            policy.update({'CPU': (50,(60,70,80))})
        with self.assertRaises(OSError):
            policy.update({'GPU': (-1,(60,70,80))})
        with patch.object(svc,'gpu_request',return_value='GPU unavailable'):
            with self.assertRaises(OSError):
                svc.system_samples(Mock(glob=Mock(return_value=[])))
