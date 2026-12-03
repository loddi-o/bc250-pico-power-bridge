"""Backend tests: python3 -m unittest discover -s tests (from decky-plugin/)."""

import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

import main  # noqa: E402


class FakeSysfs:
    def __init__(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.root = os.path.join(self.tmp.name, "power_supply")
        self.hid = os.path.join(self.tmp.name, "hid")
        os.makedirs(self.root)
        os.makedirs(self.hid)

    def add(self, name, capacity="80", status="Discharging", hid_id="0003:0000054C:00000CE6", hid_name="Sony Interactive Entertainment DualSense Wireless Controller"):
        base = os.path.join(self.root, name)
        os.makedirs(base)
        if capacity is not None:
            with open(os.path.join(base, "capacity"), "w") as f:
                f.write(capacity + "\n")
        if status is not None:
            with open(os.path.join(base, "status"), "w") as f:
                f.write(status + "\n")
        if hid_id is not None:
            dev = os.path.join(self.hid, name)
            os.makedirs(dev)
            with open(os.path.join(dev, "uevent"), "w") as f:
                f.write(f"HID_ID={hid_id}\nHID_NAME={hid_name}\nHID_UNIQ=\n")
            os.symlink(dev, os.path.join(base, "device"))
        return base

    def close(self):
        self.tmp.cleanup()


class ReadPadsTest(unittest.TestCase):
    def setUp(self):
        self.fs = FakeSysfs()

    def tearDown(self):
        self.fs.close()

    def test_usb_dualsense_discharging(self):
        self.fs.add("ps-controller-battery-aa:bb:cc:dd:ee:ff", capacity="55", status="Discharging")
        pads = main.read_pads(self.fs.root)
        self.assertEqual(len(pads), 1)
        pad = pads[0]
        self.assertEqual(pad["id"], "aa:bb:cc:dd:ee:ff")
        self.assertEqual(pad["model"], "DualSense")
        self.assertEqual(pad["bus"], "usb")
        self.assertEqual(pad["capacity"], 55)
        self.assertEqual(pad["status"], "Discharging")
        self.assertEqual(pad["controller_type"], 45)

    def test_charging_and_full(self):
        self.fs.add("ps-controller-battery-01", capacity="35", status="Charging")
        self.fs.add("ps-controller-battery-02", capacity="100", status="Full")
        pads = {p["id"]: p for p in main.read_pads(self.fs.root)}
        self.assertEqual(pads["01"]["status"], "Charging")
        self.assertEqual(pads["02"]["status"], "Full")
        self.assertEqual(pads["02"]["capacity"], 100)

    def test_bluetooth_and_models_are_reported(self):
        self.fs.add("ps-controller-battery-bt", hid_id="0005:0000054C:00000DF2")
        self.fs.add("ps-controller-battery-ds4", hid_id="0003:0000054C:000009CC")
        pads = {p["id"]: p for p in main.read_pads(self.fs.root)}
        self.assertEqual(pads["bt"]["bus"], "bluetooth")
        self.assertEqual(pads["bt"]["model"], "DualSense Edge")
        self.assertEqual(pads["ds4"]["model"], "DualShock 4")
        self.assertEqual(pads["ds4"]["controller_type"], 34)

    def test_other_supplies_are_ignored(self):
        self.fs.add("BAT0")
        self.fs.add("hidpp_battery_0")
        self.assertEqual(main.read_pads(self.fs.root), [])

    def test_missing_directory(self):
        self.assertEqual(main.read_pads(os.path.join(self.fs.root, "nope")), [])

    def test_corrupt_values(self):
        self.fs.add("ps-controller-battery-x", capacity="garbage", status="Exploding", hid_id="zz")
        pad = main.read_pads(self.fs.root)[0]
        self.assertIsNone(pad["capacity"])
        self.assertEqual(pad["status"], "Unknown")
        self.assertEqual(pad["bus"], "other")

    def test_missing_files_and_device(self):
        self.fs.add("ps-controller-battery-y", capacity=None, status=None, hid_id=None)
        pad = main.read_pads(self.fs.root)[0]
        self.assertIsNone(pad["capacity"])
        self.assertEqual(pad["status"], "Unknown")
        self.assertEqual(pad["bus"], "other")

    def test_capacity_is_clamped(self):
        self.fs.add("ps-controller-battery-z", capacity="140")
        self.assertEqual(main.read_pads(self.fs.root)[0]["capacity"], 100)


class SettingsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.tmp.name, "sub", "settings.json")
        self.settings = main.SettingsFile(self.path)

    def tearDown(self):
        self.tmp.cleanup()

    def test_defaults_when_missing(self):
        self.assertEqual(self.settings.load(), main.DEFAULT_SETTINGS)

    def test_roundtrip_and_validation(self):
        saved = self.settings.save({
            "show_qam": False,
            "color": "custom",
            "custom_hue": 999,
            "low_threshold": 2,
            "style": "nonsense",
            "show_percent": "yes",
            "unknown": 1,
        })
        self.assertFalse(saved["show_qam"])
        self.assertEqual(saved["color"], "custom")
        self.assertEqual(saved["custom_hue"], 359)
        self.assertEqual(saved["low_threshold"], 5)
        self.assertEqual(saved["style"], "controller")
        self.assertTrue(saved["show_percent"])
        self.assertNotIn("unknown", saved)
        self.assertEqual(self.settings.load(), saved)

    def test_corrupt_file(self):
        os.makedirs(os.path.dirname(self.path))
        with open(self.path, "w") as f:
            f.write("{not json")
        self.assertEqual(self.settings.load(), main.DEFAULT_SETTINGS)

    def test_file_is_json(self):
        self.settings.save({"color": "red"})
        with open(self.path) as f:
            self.assertEqual(json.load(f)["color"], "red")


if __name__ == "__main__":
    unittest.main()
