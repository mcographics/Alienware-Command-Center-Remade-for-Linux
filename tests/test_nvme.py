import unittest
from backend.aurorad import StorageCooling, raised_mode, DEFAULT, MAX, storage_samples


class StorageTests(unittest.TestCase):
    def test_curve(self):
        policy = StorageCooling(dict(fans=["max", "slot/temp1"]))
        for t, target in zip([39,40,45,50,55,60,65,70,69,68,45],
                             [25,30,40,50,65,80,90,100,100,90,80]):
            self.assertEqual(policy.update({"slot": ({"temp1": 30, "temp2": t}, 70)}),
                             [target, 25])
        with self.assertRaises(OSError):
            policy.update({"slot": ({"temp1": 30}, 70)})
        self.assertEqual(StorageCooling(dict(fans=["max","max"])).update(
            {"a": ({"temp1": 60},60)}), [100,100])

    def test_priority(self):
        for fan in range(2):
            duties = [25,25]
            duties[fan] = 80
            mode = raised_mode(DEFAULT, duties, 49000, 32000)
            nodes = list(map(int, mode.split()[1:]))
            self.assertEqual(nodes[6*fan:6*fan+6], [30,32,34,20,22,24])
            self.assertTrue(all(a <= b for a,b in zip(nodes, list(map(int, DEFAULT.split()[1:]))*2)))
        self.assertEqual(raised_mode(DEFAULT,[65,25],49000,32000,100),
                         "curve 30 32 34 20 22 24 30 32 34 20 22 24")
        self.assertEqual(raised_mode("manual 100 45",[50,65],49000,32000),"manual 100 75")
        self.assertEqual(raised_mode(DEFAULT,[90,25],29000,18000), MAX)
        self.assertEqual(raised_mode(MAX,[100,75],49000,32000), MAX)
        self.assertEqual(raised_mode("fixed 50",[75,60],49000,32000),"manual 75 60")
        self.assertEqual(raised_mode("auto",[100,100],49000,32000),"auto")

    def test_failure_returns_to_firmware(self):
        from backend import aurorad
        from unittest.mock import Mock, patch
        import tempfile
        from pathlib import Path
        with tempfile.TemporaryDirectory() as tmp:
            hw = Mock()
            hw.snapshot.return_value = ("auto", [0,0], [], [])
            hw.thermal.return_value = (50000,100000,49000,32000)
            controller = aurorad.Controller(hw, Path(tmp)/"mode")
            controller.mode = DEFAULT
            controller.storage = StorageCooling({"fans":["max","max"]})
            hw.write.reset_mock()
            with patch.object(aurorad, "storage_samples", return_value={}):
                controller.tick()
            hw.write.assert_called_once_with("auto")
            self.assertEqual(controller.active, "auto")
            self.assertIn("disappeared", controller.error)
