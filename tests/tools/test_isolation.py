import unittest

from tools.isolate_physical_gpu import distribution, summarize
from tools.measure_performance import require_private_wayland


class IsolationTest(unittest.TestCase):
    def test_nearest_rank_and_misses(self):
        self.assertEqual(distribution([4, 8, 12, 20])["p50_ms"], 8)
        result = summarize({"swapMs": [6, 7, 11], "syncMs": [], "renderCpuMs": [], "gpuMs": []})
        self.assertEqual(result["missed_intervals"], 1)
        self.assertEqual(result["over_budget"], 2)
        self.assertEqual(result["missed_ratio"], 1 / 3)

    def test_idle_has_no_frame_ratio(self):
        result = summarize({"swapMs": [], "syncMs": [], "renderCpuMs": [], "gpuMs": []})
        self.assertIsNone(result["missed_ratio"])

    def test_host_socket_is_rejected(self):
        with self.assertRaisesRegex(RuntimeError, "host desktop"):
            require_private_wayland({"XDG_RUNTIME_DIR": "/run/user/1000", "WAYLAND_DISPLAY": "wayland-1"})

    def test_missing_socket_is_rejected(self):
        with self.assertRaisesRegex(RuntimeError, "private headless"):
            require_private_wayland({})
