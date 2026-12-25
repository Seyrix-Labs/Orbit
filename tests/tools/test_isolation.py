import unittest
import os
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

from tools.isolate_physical_gpu import distribution, heap_summary, summarize
from tools.measure_performance import private_environment, require_private_wayland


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

    def test_child_environment_excludes_host_endpoints(self):
        with patch.dict(os.environ, {"NIRI_SOCKET": "/host/niri", "WAYLAND_SOCKET": "5",
                                     "DISPLAY": ":0", "SWAYSOCK": "/host/sway",
                                     "QT_QPA_PLATFORM": "xcb"}):
            env = private_environment("/private", "test")
        self.assertEqual(env["WAYLAND_DISPLAY"], "test")
        self.assertEqual(env["XDG_RUNTIME_DIR"], "/private")
        self.assertEqual(env["QT_QPA_PLATFORM"], "wayland")
        self.assertTrue({"NIRI_SOCKET", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK"}.isdisjoint(env))

    def test_heap_summary_counts_bytes_not_objects(self):
        with TemporaryDirectory() as directory:
            profile = Path(directory) / "heap"
            profile.write_text("  2: 4096 [ 2: 4096] @ 0x1010\n"
                               "1000-2000 r-xp 00000000 00:00 1 /lib/example.so\n")
            with patch("tools.isolate_physical_gpu.subprocess.run") as resolve:
                resolve.return_value.stdout = "example\n"
                summary = heap_summary(profile)
        self.assertEqual(summary["live_bytes_by_first_library"], {"example.so": 4096})
