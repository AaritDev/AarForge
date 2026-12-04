import unittest

from worker import _warmup_steps, validate_dependency_versions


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


if __name__ == "__main__":
    unittest.main()
