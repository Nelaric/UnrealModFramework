# Copyright (c) 2026 Nelaric Contributors
"""Regression cases for TestSuite continuation, prerequisite errors and final counts."""

from contextlib import redirect_stdout
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

SUITE = Path(__file__).resolve().parents[1] / "TestSuite"
sys.path.insert(0, str(SUITE))
from Source.Infrastructure.Python import TestRunner as runner


class RunnerTests(unittest.TestCase):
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
                patch.object(runner, "prepare", side_effect=AssertionError("Unexpected preparation")), redirect_stdout(output),
            ):
                self.assertEqual(runner.main(SUITE, "Game"), 1)
            self.assertEqual(json.loads(counts.read_text()),
                             {"total": 5, "passed": 1, "failed": 3, "not_run": 1, "cancelled": 0})
            self.assertIn("[5/5] Final: Passed", output.getvalue())
            self.assertIn("Total: 5, Passed: 1, Errors: 4 (Failed: 3, Not run: 1), Cancelled: 0", output.getvalue())

    def test_failed_shared_preparation_is_attempted_once_and_only_blocks_its_consumers(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            worker = root / "Source/Infrastructure/Python/Prepare.py"
            worker.parent.mkdir(parents=True)
            worker.write_text("raise SystemExit('host preparation failed')", encoding="utf-8")
            dependent = root / "dependent.py"
            dependent.write_text("from Source.Infrastructure.Python.TestContext import TestContext\n"
                                 "TestContext().require_stage('HostBuild')", encoding="utf-8")
            independent = root / "independent.py"
            independent.write_text("print('independent case finished')", encoding="utf-8")
            counts = root / "counts.json"
            output = io.StringIO()
            with (
                patch.dict(os.environ, _UMF_TEST_REPORT=str(counts), PYTHONPATH=str(SUITE)),
                patch.object(sys, "argv", ["RunGameTest.py"]),
                patch.object(runner, "discover_tests", return_value=[
                    ("First", dependent), ("Second", dependent), ("Independent", independent)]),
                redirect_stdout(output),
            ):
                self.assertEqual(runner.main(root, "Game"), 1)
            self.assertEqual(output.getvalue().count("Preparing HostBuild"), 1)
            self.assertIn("[3/3] Independent: Passed", output.getvalue())
            self.assertEqual(json.loads(counts.read_text()),
                             {"total": 3, "passed": 1, "failed": 0, "not_run": 2, "cancelled": 0})

    def test_only_declared_unavailable_inputs_cancel_their_dependent_cases(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            worker = root / "Source/Infrastructure/Python/Prepare.py"
            worker.parent.mkdir(parents=True)
            worker.write_text("from Source.Infrastructure.Python.TestContext import TestContext\n"
                              "TestContext().require_input('Author-Pak', False, 'missing author input')", encoding="utf-8")
            dependent = root / "dependent.py"
            dependent.write_text("from Source.Infrastructure.Python.TestContext import TestContext\n"
                                 "TestContext().require_stage('Author-Pak')", encoding="utf-8")
            independent = root / "independent.py"
            independent.write_text("print('independent case finished')", encoding="utf-8")
            report, input_record = root / "counts.json", root / "input-record.json"
            for reason, status, errors in (("Editor has no published Pak author project.", "Cancelled", 0),
                                           ("", "Not run", 1)):
                with self.subTest(status=status):
                    input_record.write_text(json.dumps({"prerequisites": {"Author-Pak": reason}}), encoding="utf-8")
                    output = io.StringIO()
                    with (
                        patch.dict(os.environ, _UMF_TEST_REPORT=str(report), UMF_TEST_INPUTS=str(input_record),
                                   PYTHONPATH=str(SUITE)),
                        patch.object(sys, "argv", ["RunGameTest.py"]),
                        patch.object(runner, "discover_tests", return_value=[
                            ("First", dependent), ("Second", dependent), ("Independent", independent)]),
                        redirect_stdout(output),
                    ):
                        self.assertEqual(runner.main(root, "Game"), errors)
                    self.assertEqual(output.getvalue().count("Preparing Author-Pak"), 1)
                    self.assertIn(f"[2/3] Second: {status}", output.getvalue())
                    self.assertIn("[3/3] Independent: Passed", output.getvalue())
                    self.assertIn(reason or "Editor declared Author-Pak available: missing author input", output.getvalue())
                    self.assertEqual(json.loads(report.read_text()),
                                     {"total": 3, "passed": 1, "failed": 0, "not_run": 2 * errors,
                                      "cancelled": 2 * (1 - errors)})
