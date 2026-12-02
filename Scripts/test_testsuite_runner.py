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
            self.assertEqual(json.loads(counts.read_text()), {"total": 4, "passed": 1, "failed": 2, "not_run": 1})
            self.assertIn("[4/4] Final: Passed", output.getvalue())
            self.assertIn("Total: 4, Passed: 1, Errors: 3 (Failed: 2, Not run: 1)", output.getvalue())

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
            self.assertEqual(json.loads(counts.read_text()), {"total": 3, "passed": 1, "failed": 0, "not_run": 2})
