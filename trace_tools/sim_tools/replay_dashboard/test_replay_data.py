"""Run from sim_tools with python -m unittest replay_dashboard.test_replay_data."""

from pathlib import Path
import tempfile
import unittest

from replay_dashboard.replay_dashboard_data import load_ride, sample_capture


class ReplayChannels(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.path = Path(directory.name) / "sample.mlog"

    def test_sample_channels_and_timebase(self):
        self.path.write_bytes(sample_capture())
        ride = load_ride(self.path, self.path.name)
        self.assertEqual(ride["duration"], 77)
        self.assertEqual(ride["fixes"][0], [0, 410, 12])
        self.assertEqual(ride["accuracy"][0], [0, .1])
        self.assertEqual(ride["maxima"][:2], [42, 38])
        self.assertEqual(ride["gyro"][-1][0], 77)
        self.assertNotIn("imu", ride)
        raw = load_ride(self.path, self.path.name, include_raw=True)
        self.assertEqual(ride["gyro"], [[t, *axes[3:]] for t, *axes in raw["imu"]])
        self.assertNotIn("gyro", raw)

    def test_invalid_fixes_are_excluded(self):
        path = self.path.with_suffix(".csv")
        path.write_text(
            "kind,timestamp_ms,position_valid,altitude_mm,satellites,ground_speed_cm_s\n"
            "position,700,0,500000,2,200\nposition,800,1,123456,11,1000\n",
            encoding="utf-8")
        ride = load_ride(path, path.name)
        self.assertEqual(ride["fixes"], [[.1, 123.456, 11]])
        self.assertEqual(ride["speed"], [[.1, 36]])
        self.assertEqual(ride["gyro"], [])


if __name__ == "__main__":
    unittest.main()
