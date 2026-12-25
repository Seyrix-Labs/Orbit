import unittest
from unittest.mock import Mock

from tools.measure_full_application import Probe, SanitizerFailure


class ProbeShutdownTest(unittest.TestCase):
    def test_sanitizer_exit_is_a_failure(self):
        probe = Probe.__new__(Probe)
        probe.process = Mock(returncode=66)
        probe.process.poll.return_value = 66
        probe.process.communicate.return_value = (None, b"")
        probe.pending = b""
        probe.sanitizer_reports = []
        with self.assertRaises(SanitizerFailure):
            probe.finish()

    def test_unrelated_failure_is_not_classified_as_sanitizer(self):
        probe = Probe.__new__(Probe)
        probe.process = Mock(returncode=1)
        probe.process.poll.return_value = 1
        probe.process.communicate.return_value = (None, b"")
        probe.pending = b""
        probe.sanitizer_reports = []
        with self.assertRaisesRegex(RuntimeError, "shutdown failed"):
            probe.finish()
