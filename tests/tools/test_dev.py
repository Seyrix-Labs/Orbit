import contextlib
import io
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import dev


class DevSafeguardTests(unittest.TestCase):
    def test_clean_removes_only_managed_debug_build(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            managed = root / "build" / "debug"
            unrelated = root / "build" / "tsan-qt" / "evidence.txt"
            managed.mkdir(parents=True)
            unrelated.parent.mkdir(parents=True)
            (managed / "generated.o").touch()
            unrelated.write_text("preserve")

            with patch.object(dev, "ROOT", root), patch.object(dev, "BUILD", managed):
                self.assertEqual(dev.clean(), 0)

            self.assertFalse(managed.exists())
            self.assertEqual(unrelated.read_text(), "preserve")

    def test_run_rejects_missing_display_authorization(self):
        output = io.StringIO()
        with patch.object(dev, "command") as launch, contextlib.redirect_stderr(output):
            self.assertEqual(dev.run(), 2)

        launch.assert_not_called()
        self.assertIn("explicit display target", output.getvalue())


if __name__ == "__main__":
    unittest.main()
