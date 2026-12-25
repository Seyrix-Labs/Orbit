import unittest

from tools.validate_physical_gpu import pacing


class PacingTest(unittest.TestCase):
    def test_intervals_and_missing_samples(self):
        self.assertEqual(pacing([5, 7, 9])["median_ms"], 7)
        with self.assertRaises(AssertionError):
            pacing([5])
