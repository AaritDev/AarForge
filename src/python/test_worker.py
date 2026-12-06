import tempfile
import os
import sys
import types
import unittest
from pathlib import Path
from unittest.mock import patch

import worker
from worker import _ollama_gguf_reference, _warmup_steps, validate_dependency_versions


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


class OllamaGgufReferenceTests(unittest.TestCase):
    def test_single_file_reference_uses_the_exported_file_without_linking(self) -> None:
        with tempfile.TemporaryDirectory() as temporary_directory:
            output = Path(temporary_directory)
            source = output / 'model.gguf'
            self.assertEqual(_ollama_gguf_reference([source], output), source)

    def test_sharded_model_reference_uses_original_shard_paths(self) -> None:
        with tempfile.TemporaryDirectory() as temporary_directory:
            output = Path(temporary_directory)
            shards = [output / 'model-00001-of-00002.gguf', output / 'model-00002-of-00002.gguf']
            self.assertEqual(
                _ollama_gguf_reference(shards, output, 'model'),
                output / 'model-*.gguf',
            )

    def test_rejects_multiple_files_without_a_shard_stem(self) -> None:
        with tempfile.TemporaryDirectory() as temporary_directory:
            output = Path(temporary_directory)
            files = [output / 'first.gguf', output / 'second.gguf']
            with self.assertRaisesRegex(SystemExit, "ambiguous GGUF file set"):
                _ollama_gguf_reference(files, output)

    def test_export_writes_modelfile_with_original_gguf_path(self) -> None:
        with tempfile.TemporaryDirectory() as temporary_directory:
            root = Path(temporary_directory)
            export_dir = root / 'run' / 'gguf'
            run_dir = root / 'run'
            model_path = export_dir / 'trained model.Q4_K_M.gguf'

            class FakeModel:
                def save_pretrained_gguf(self, destination: str, _tokenizer: object, **_kwargs: object) -> None:
                    output = Path(destination)
                    output.mkdir(parents=True, exist_ok=True)
                    (output / model_path.name).write_bytes(b'GGUF')

            class FakeFastLanguageModel:
                @staticmethod
                def from_pretrained(**_kwargs: object) -> tuple[FakeModel, object]:
                    return FakeModel(), object()

            unsloth = types.ModuleType('unsloth')
            unsloth.FastLanguageModel = FakeFastLanguageModel
            environment = {
                'AARFORGE_ADAPTER_DIR': str(run_dir / 'adapter'),
                'AARFORGE_GGUF_DIR': str(export_dir),
                'AARFORGE_MAX_SEQ_LENGTH': '1024',
                'AARFORGE_RUN_DIR': str(run_dir),
                'AARFORGE_SYSTEM_PROMPT': 'Test assistant',
                'AARFORGE_MODEL_TEMP': '0.7',
            }
            with patch.dict(sys.modules, {'unsloth': unsloth}), patch.dict(os.environ, environment):
                worker.export()

            self.assertEqual(model_path.read_bytes(), b'GGUF')
            self.assertIn(f'FROM {model_path.as_posix()}', (run_dir / 'Modelfile').read_text())
            self.assertFalse((export_dir / 'main.gguf').exists())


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
