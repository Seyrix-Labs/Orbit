import unittest
from unittest.mock import patch

from tools import thermal_guard


class ThermalGuardTest(unittest.TestCase):
    def test_hot_cpu_never_launches(self):
        with patch.object(thermal_guard, "cpu_temperature", return_value=90_000), \
             patch.object(thermal_guard.subprocess, "Popen") as launch, \
             patch("sys.argv", ["guard", "--", "command"]):
            with self.assertRaises(RuntimeError):
                thermal_guard.main()
            launch.assert_not_called()

    def test_cutoff_stops_process_group(self):
        with patch.object(thermal_guard, "cpu_temperature", side_effect=[40_000, 90_000]), \
             patch.object(thermal_guard.subprocess, "Popen") as launch, \
             patch.object(thermal_guard.os, "killpg") as kill, \
             patch("sys.argv", ["guard", "--", "command"]):
            launch.return_value.poll.return_value = None
            launch.return_value.pid = 123
            with self.assertRaises(RuntimeError):
                thermal_guard.main()
            kill.assert_called_once_with(123, thermal_guard.signal.SIGTERM)
            launch.return_value.wait.assert_called_once()


if __name__ == "__main__":
    unittest.main()
