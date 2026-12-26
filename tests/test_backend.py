"""Isolated tests. No hardware writes or privilege requirements."""
import os
from pathlib import Path
import socket
import tempfile
import unittest
from unittest.mock import patch

from backend import aurorad as svc


class LightingTests(unittest.TestCase):
    def test_lighting_is_separate_from_cooling(self):
        with tempfile.TemporaryDirectory() as tmp:
            hw = svc.Hardware.__new__(svc.Hardware)
            hw.dev = Path(tmp)
            led = hw.dev / "alienfx"
            led.touch()
            for bad in ("rgb 0 abcdef", "rgb 8 123456", "rgb 7 fffffg",
                        "rgb 7 00ffff\nauto", "rgb 7 123", "fixed 100"):
                with self.assertRaises(ValueError):
                    hw.lighting(bad)
            self.assertEqual(led.read_bytes(), b"")
            with self.assertRaises(ValueError):
                svc.validate("rgb 7 00ffff")
            with patch.object(svc.time, "monotonic", return_value=10):
                self.assertEqual(hw.lighting("rgb 7 00ffff"), 45)
                with self.assertRaises(ValueError):
                    hw.lighting("rgb 1 ff0000")
            self.assertEqual(led.read_bytes(), b"7 00ffff\n")
            with patch.object(svc.time, "monotonic", side_effect=[11, 11.03125, 11.1]):
                self.assertEqual(hw.lighting("rgb 7 00ffff"), 130)
                with self.assertRaises(ValueError):
                    hw.lighting("rgb 7 000000")
            self.assertFalse((hw.dev / "chassis_control").exists())


class Device:
    def __init__(self):
        self.mode = "auto"
        self.package = 50000
        self.fault = False

    def thermal(self):
        return self.package, 100000, 49000, 35000

    def snapshot(self):
        if self.mode == "auto":
            return "auto", [0, 0], [51, 0], [5310, 350, 0]
        if self.fault:
            return "fixed", [0, 0], [0, 0], [5300, 0, 0]
        return self.mode.split()[0], [224]*2, [255 if self.mode == svc.MAX else 153]*2, [5300, 1100, 1200]

    def write(self, value):
        if value != "keep":
            self.mode = value


class Backend(unittest.TestCase):
    def test_preset_cutoffs(self):
        hw = svc.Hardware.__new__(svc.Hardware)
        hw.package = hw.hwmon = Path(".")
        for cpu, case, reason in [(126000, 35000, "Invalid"), (74000, 60000, "below 60"),
                                  (0, 35000, "Invalid")]:
            with patch.object(svc, "read", side_effect=[80000, 100000, cpu, case]):
                with self.assertRaisesRegex(OSError, reason):
                    hw.thermal()
        with patch.object(svc, "read", side_effect=[80000, 100000, 83000, 59999]):
            self.assertEqual(hw.thermal(), (80000, 100000, 83000, 59999))

    def test_input(self):
        for bad in ["fixed 0", "fixed 59", "max", "keep", "auto\nkeep", "manual 45 0",
                    "curve 51 52 68 38 42 46", "curve 51 59 68 38 42 47",
                    "curve 51 59 69 38 42 46", "manual 60 75 45", "auto;id", "fixed 060"]:
            with self.assertRaises(ValueError):
                svc.validate(bad)
        for good in ["manual 45 100", "fixed 60", svc.MAX, svc.DEFAULT, "auto"]:
            self.assertEqual(svc.validate(good), good)

    def test_peer(self):
        a,b = socket.socketpair()
        with a,b:
            a.sendall(b"fixed 60\n")
            with self.assertRaises(ValueError):
                svc.request(b, os.getuid()+1)
            self.assertEqual(svc.request(b, os.getuid()), "fixed 60")
            a.sendall(b"fixed 60\nauto\n")
            with self.assertRaises(ValueError):
                svc.request(b, os.getuid())

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name)/"mode.json"
        self.hw = Device()
        self.c = svc.Controller(self.hw,self.path)

    def apply(self, cmd):
        with patch.object(svc.time,"monotonic",side_effect=[0,7]):
            self.c.apply(cmd)

    def test_independent_curves(self):
        from backend import gpu
        split = svc.DEFAULT + " 40 50 60 30 35 40"
        svc.validate(split)
        svc.validate(split + " 55 65 75")
        for bad in (" 40 50", " 39 65 75", " 55 56 75", " 55 65 76"):
            with self.assertRaises(ValueError):
                svc.validate(split + bad)
        nodes = gpu.parse(b"55 65 75")
        for t, previous, duty in [(54,0,45),(55,45,60),(65,60,75),(75,75,100),(74,100,100),(73,100,75)]:
            self.assertEqual(gpu.target(t,nodes,previous), duty)
        with patch.object(self.hw, "snapshot", return_value=("curve", [224]*2, [115,191], [5300,900,1500])):
            self.c.verify(split)
            with self.assertRaises(OSError):
                self.c.verify(svc.DEFAULT)

    def test_half_duty(self):
        svc.validate("fixed 50")
        self.hw.mode = "fixed 50"
        self.c.verify("fixed 50", spinup=True)
        with self.assertRaises(OSError):
            self.c.verify("fixed 50")
        with patch.object(self.hw, "snapshot", return_value=("fixed", [224]*2, [128]*2, [5300, 900, 950])):
            self.c.verify("fixed 50")

    def test_restart_resume(self):
        self.apply(svc.DEFAULT)
        self.apply("fixed 60")
        self.hw.write("auto")
        with patch.object(svc.time,"monotonic",side_effect=[0,7]), patch.object(svc,"sleep_clock",return_value=1):
            other = svc.Controller(self.hw,self.path)
        self.assertEqual(other.status()["mode"], "fixed 60")
        self.assertEqual(other.status()["curve"], svc.DEFAULT)
        self.hw.write("auto")
        with patch.object(svc.time,"monotonic",side_effect=[0,7]), patch.object(svc,"sleep_clock",return_value=15):
            other.tick()
        self.assertEqual(other.status()["mode"],"fixed 60")

    def test_emergency(self):
        self.apply("fixed 60")
        for temperature, expected in [(91000,svc.MAX),(87000,svc.MAX),(84000,"fixed 60")]:
            self.hw.package=temperature
            self.c.tick()
            self.assertEqual(self.c.status()["effective"],expected)
        self.hw.fault=True
        self.c.tick()
        self.assertEqual(self.hw.mode,"auto")
        self.assertTrue(self.c.error)

    def test_unconfirmed(self):
        self.hw.fault=True
        self.apply(svc.MAX)
        self.assertTrue(self.c.error)
        self.assertFalse(self.path.exists())
        self.assertEqual(self.hw.mode,"auto")


if __name__=="__main__":
    unittest.main()
