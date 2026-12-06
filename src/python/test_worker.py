import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import worker
from worker import _create_hard_link, _warmup_steps, validate_dependency_versions


class DependencyVersionTests(unittest.TestCase):
    def test_supported_upper_bounds_are_inclusive_where_intended(self) -> None:
        validate_dependency_versions("2.14.9+cu124", "5.17.0", "1.15.0")

    def test_rejects_torch_at_exclusive_limit(self) -> None:
        with self.assertRaisesRegex(SystemExit, "AarForge requires PyTorch < 2.15.0"):
            validate_dependency_versions("2.15.0", "5.17.0", "1.15.0")

    def test_rejects_transformers_above_limit(self) -> None:
        with self.assertRaisesRegex(SystemExit, "AarForge requires Transformers <= 5.17.0"):
            validate_dependency_versions("2.14.9", "5.17.1", "1.15.0")

    def test_rejects_trl_above_limit(self) -> None:
        with self.assertRaisesRegex(SystemExit, "AarForge requires TRL <= 1.15.0"):
            validate_dependency_versions("2.14.9", "5.17.0", "1.15.1")


class WarmupStepTests(unittest.TestCase):
    def test_rounds_three_percent_warmup_up_to_a_whole_step(self) -> None:
        self.assertEqual(_warmup_steps(1), 1)
        self.assertEqual(_warmup_steps(60), 2)
        self.assertEqual(_warmup_steps(100), 3)


class HardLinkTests(unittest.TestCase):
    def test_creates_a_shared_file_reference_without_copying(self) -> None:
        with tempfile.TemporaryDirectory() as temporary_directory:
            source = Path(temporary_directory) / 'model.gguf'
            reference = Path(temporary_directory) / 'main.gguf'
            source.write_bytes(b'GGUF')

            _create_hard_link(source, reference, 'test model')

            self.assertTrue(source.samefile(reference))
            self.assertEqual(reference.read_bytes(), b'GGUF')


class PythonRuntimeTests(unittest.TestCase):
    def test_preflight_reports_missing_gguf_conversion_dependencies(self) -> None:
        from unittest.mock import patch

        with patch.object(worker.sys, "version_info", (3, 13, 0, "final", 0)):
            with patch.object(worker.sys, "version", "3.13.0"):
                with patch(
                    "importlib.util.find_spec",
                    side_effect=lambda name: None if name == "mistral_common" else object(),
                ):
                    with self.assertRaisesRegex(SystemExit, "mistral_common.*Re-run aarforge-install"):
                        worker.preflight()

    def test_windows_rejects_python_versions_without_supported_wheels(self) -> None:
        with patch.object(worker.sys, 'platform', 'win32'):
            with patch.object(worker.sys, 'version_info', (3, 13, 0, 'final', 0)):
                with patch.object(worker.sys, 'version', '3.13.0'):
                    with self.assertRaisesRegex(SystemExit, 'Windows requires Python 3.12'):
                        worker.preflight()


if __name__ == "__main__":
    unittest.main()
