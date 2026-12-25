"""Tests of configure.py: python -m unittest discover -s tools/ci -p "test_*.py"."""

import unittest

import configure


class ConfigureTest(unittest.TestCase):
    def run_with(self, results):
        """Configures with the given (exit code, download failed) results; returns the code and the pauses."""
        remaining = list(results)
        pauses = []
        code = configure.configure(lambda: remaining.pop(0), pauses.append)
        self.assertEqual(remaining, [], "every prepared result is used")
        return code, pauses

    def test_success_needs_one_run(self):
        self.assertEqual(self.run_with([(0, False)]), (0, []))

    def test_a_failed_download_is_tried_again(self):
        self.assertEqual(self.run_with([(1, True), (1, True), (0, False)]), (0, [30, 60]))

    def test_other_errors_fail_at_once(self):
        self.assertEqual(self.run_with([(1, False)]), (1, []))
        self.assertEqual(self.run_with([(1, True), (2, False)]), (2, [30]))

    def test_a_lasting_outage_fails_after_the_last_pause(self):
        runs = [(1, True)] * (len(configure.PAUSES) + 1)
        self.assertEqual(self.run_with(runs), (1, list(configure.PAUSES)))

    def test_the_exit_code_of_cmake_is_passed_on(self):
        self.assertEqual(configure.run_cmake(["-E", "true"]), (0, False))
        self.assertEqual(configure.run_cmake(["-E", "false"]), (1, False))
        self.assertEqual(configure.run_cmake(["-E", "echo", "Each download failed!"]), (0, True))


if __name__ == "__main__":
    unittest.main()
