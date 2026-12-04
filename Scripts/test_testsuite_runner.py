# Copyright (c) 2026 Nelaric Contributors
"""Regression cases for TestSuite continuation, prerequisite errors and final counts."""

import io
import json
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch

SUITE = Path(__file__).resolve().parents[1] / "TestSuite"
# Source is a top-level package only when TestSuite is on the import path.
sys.path.insert(0, str(SUITE))
from Source.Infrastructure.Python import TestRunner as runner  # noqa: E402


class RunnerTests(unittest.TestCase):
    def test_windows_workspace_cleanup_retries_sharing_violations(self):
        locked = PermissionError("executable is held open")
        locked.winerror = 32
        denied = PermissionError("cleanup access denied")
        denied.winerror = 5
        directory = SimpleNamespace(name="case", cleanup=Mock(side_effect=[locked, None]))
        with (
            patch.object(runner, "os", SimpleNamespace(name="nt")),
            patch.object(runner.tempfile, "TemporaryDirectory", return_value=directory),
            patch.object(runner.time, "sleep") as sleep,
        ):
            with runner.test_directory() as work:
                self.assertEqual(work, "case")
            self.assertEqual(directory.cleanup.call_count, 2)
            directory.cleanup.side_effect = denied
            with self.assertRaisesRegex(PermissionError, "cleanup access denied"), runner.test_directory():
                pass
            sleep.assert_called_once_with(0.2)

    def test_failures_and_missing_prerequisites_do_not_skip_the_last_case(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            tests = []
            for name, body in (
                ("Broken", "raise AssertionError('deliberately broken')"),
                ("Blocked", "from Source.Infrastructure.Python.TestContext import not_run\nnot_run('missing SDK')"),
                ("BareExit77", "raise SystemExit(77)"),
                ("BareExit78", "raise SystemExit(78)"),
                ("Final", "print('ran after all failures')"),
            ):
                script = root / f"{name}.py"
                script.write_text(body, encoding="utf-8")
                tests.append((name, script))
            counts = root / "counts.json"
            output = io.StringIO()
            with (
                patch.dict(os.environ, _UMF_TEST_REPORT=str(counts)),
                patch.object(sys, "argv", ["RunGameTest.py"]),
                patch.object(runner, "discover_tests", return_value=tests),
                patch.object(runner, "prepare", side_effect=AssertionError("Unexpected preparation")),
                redirect_stdout(output),
            ):
                self.assertEqual(runner.main(SUITE, "Game"), 1)
            self.assertEqual(
                json.loads(counts.read_text()), {"total": 5, "passed": 1, "failed": 3, "not_run": 1, "cancelled": 0}
            )
            self.assertIn("[5/5] Final: Passed", output.getvalue())
            self.assertIn("Total: 5, Passed: 1, Errors: 4 (Failed: 3, Not run: 1), Cancelled: 0", output.getvalue())

    def test_failed_shared_preparation_is_attempted_once_and_only_blocks_its_consumers(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            worker = root / "Source/Infrastructure/Python/Prepare.py"
            worker.parent.mkdir(parents=True)
            worker.write_text("raise SystemExit('host preparation failed')", encoding="utf-8")
            dependent = root / "dependent.py"
            dependent.write_text(
                "from Source.Infrastructure.Python.TestContext import TestContext\n"
                "TestContext().require_stage('HostBuild')",
                encoding="utf-8",
            )
            independent = root / "independent.py"
            independent.write_text("print('independent case finished')", encoding="utf-8")
            counts = root / "counts.json"
            output = io.StringIO()
            with (
                patch.dict(os.environ, _UMF_TEST_REPORT=str(counts), PYTHONPATH=str(SUITE)),
                patch.object(sys, "argv", ["RunGameTest.py"]),
                patch.object(
                    runner,
                    "discover_tests",
                    return_value=[("First", dependent), ("Second", dependent), ("Independent", independent)],
                ),
                redirect_stdout(output),
            ):
                self.assertEqual(runner.main(root, "Game"), 1)
            self.assertEqual(output.getvalue().count("Preparing HostBuild"), 1)
            self.assertIn("[3/3] Independent: Passed", output.getvalue())
            self.assertEqual(
                json.loads(counts.read_text()), {"total": 3, "passed": 1, "failed": 0, "not_run": 2, "cancelled": 0}
            )

    def test_explicit_cancellation_and_missing_required_inputs_are_distinct(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            worker = root / "Source/Infrastructure/Python/Prepare.py"
            worker.parent.mkdir(parents=True)
            dependent = root / "dependent.py"
            dependent.write_text(
                "from Source.Infrastructure.Python.TestContext import TestContext\n"
                "TestContext().require_stage('PackagedGame')",
                encoding="utf-8",
            )
            independent = root / "independent.py"
            independent.write_text("print('independent case finished')", encoding="utf-8")
            report = root / "counts.json"
            for body, message, status, errors in (
                ("cancel_test('explicit cancellation')", "explicit cancellation", "Cancelled", 0),
                ("require(False, 'missing required Game Stage')", "missing required Game Stage", "Not run", 1),
            ):
                with self.subTest(status=status):
                    worker.write_text(
                        "from Source.Infrastructure.Python.TestContext import cancel_test, require\n" + body,
                        encoding="utf-8",
                    )
                    output = io.StringIO()
                    with (
                        patch.dict(os.environ, _UMF_TEST_REPORT=str(report), PYTHONPATH=str(SUITE)),
                        patch.object(sys, "argv", ["RunGameTest.py"]),
                        patch.object(
                            runner,
                            "discover_tests",
                            return_value=[("First", dependent), ("Second", dependent), ("Independent", independent)],
                        ),
                        redirect_stdout(output),
                    ):
                        self.assertEqual(runner.main(root, "Game"), errors)
                    self.assertEqual(output.getvalue().count("Preparing PackagedGame"), 1)
                    self.assertIn(f"[2/3] Second: {status}", output.getvalue())
                    self.assertIn("[3/3] Independent: Passed", output.getvalue())
                    self.assertIn(message, output.getvalue())
                    self.assertEqual(
                        json.loads(report.read_text()),
                        {"total": 3, "passed": 1, "failed": 0, "not_run": 2 * errors, "cancelled": 2 * (1 - errors)},
                    )
