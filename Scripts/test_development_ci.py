# Copyright (c) 2026 Nelaric Contributors
"""Regression tests for Development CI's candidate, SDK and result boundaries."""

import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).parent / "CI"))
import build_target as target
import development as ci
import testsuite_handoff as handoff


def pull_request_event(*, number=129, head_repository=ci.REPOSITORY, author="contributor", head="", base=""):
    return {
        "number": number,
        "repository": {"full_name": ci.REPOSITORY},
        "pull_request": {
            "base": {"ref": "main", "sha": base},
            "head": {"repo": {"full_name": head_repository} if head_repository else None, "sha": head},
            "user": {"login": author},
        },
    }


class AuthorizationTests(unittest.TestCase):
    def test_same_repository_prs_start_engine_jobs_automatically(self):
        payload = pull_request_event()
        with patch.dict(os.environ, GITHUB_EVENT_NAME="pull_request", GITHUB_REF="refs/pull/129/merge",
                        GITHUB_ACTOR="contributor"):
            self.assertTrue(ci.engine_run(payload))
            self.assertEqual(ci.event_pr_number(payload), 129)
            for repository in ("Fork/UnrealModFramework", None):
                with self.subTest(repository=repository):
                    self.assertFalse(ci.engine_run(pull_request_event(head_repository=repository)))
            self.assertFalse(ci.engine_run(pull_request_event(author="dependabot[bot]")))
            with patch.dict(os.environ, GITHUB_ACTOR="dependabot[bot]"):
                self.assertFalse(ci.engine_run(payload))
        for event_name in ("workflow_dispatch", "push", "pull_request_target"):
            with patch.dict(os.environ, GITHUB_EVENT_NAME=event_name):
                self.assertFalse(ci.engine_run(payload))
        with patch.dict(os.environ, GITHUB_EVENT_NAME="pull_request", GITHUB_REF="refs/pull/130/merge"):
            with self.assertRaisesRegex(ValueError, "Expected a PR test merge ref"):
                ci.engine_run(payload)

    def test_fork_approval_requires_an_exact_sha_and_a_maintainer(self):
        commit, head, base = "a" * 40, "b" * 40, "c" * 40
        creator = {"type": "User", "id": 42, "login": "maintainer"}
        approval = {
            "repository": {"full_name": ci.REPOSITORY},
            "deployment": {
                "ref": commit, "sha": commit, "environment": ci.APPROVAL_ENVIRONMENT,
                "task": ci.APPROVAL_TASK, "creator": creator,
                "payload": {"pull_request": 129, "base": base, "head": head},
            },
            "sender": creator,
        }
        pr = {
            "state": "open", "merge_commit_sha": commit, "head": {"sha": head},
            "base": {"ref": "main", "sha": base, "repo": {"full_name": ci.REPOSITORY}},
        }
        main = {"object": {"sha": base}}
        with (
            patch.dict(os.environ, GITHUB_REPOSITORY=ci.REPOSITORY, GITHUB_EVENT_NAME="deployment",
                       GITHUB_SHA=commit, PUBLIC_READ_TOKEN="read"),
            patch.object(ci, "event", return_value=approval),
            patch.object(ci, "output") as outputs,
        ):
            with patch.object(ci, "api", side_effect=[{"role_name": "maintain"}, pr, main]) as api:
                ci.resolve_candidate()
                self.assertEqual([call.args[0] for call in api.call_args_list], [
                    f"/repos/{ci.REPOSITORY}/collaborators/maintainer/permission",
                    f"/repos/{ci.REPOSITORY}/pulls/129",
                    f"/repos/{ci.REPOSITORY}/git/ref/heads/main",
                ])
                self.assertEqual(dict(call.args for call in outputs.call_args_list)["engine"], "true")
            outputs.reset_mock()
            with patch.object(ci, "api", return_value={"role_name": "write"}):
                with self.assertRaisesRegex(ValueError, "requires repository maintain access"):
                    ci.resolve_candidate()
            with patch.object(ci, "api", side_effect=[{"role_name": "admin"}, {**pr, "merge_commit_sha": "d" * 40}]):
                with self.assertRaisesRegex(ValueError, "test merge commit has changed"):
                    ci.resolve_candidate()
            approval["deployment"]["ref"] = "main"
            with self.assertRaisesRegex(ValueError, "exact reviewed test merge SHA"):
                ci.resolve_candidate()
            outputs.assert_not_called()

    def test_candidate_resolver_pins_the_live_test_merge(self):
        commit, head, base = "a" * 40, "b" * 40, "c" * 40
        pr = {
            "state": "open", "merge_commit_sha": commit, "head": {"sha": head},
            "base": {"ref": "main", "sha": base, "repo": {"full_name": ci.REPOSITORY}},
        }
        main = {"object": {"sha": base}}
        with (
            patch.dict(os.environ, GITHUB_REPOSITORY=ci.REPOSITORY, GITHUB_EVENT_NAME="pull_request",
                       GITHUB_REF="refs/pull/129/merge", GITHUB_ACTOR="contributor",
                       GITHUB_SHA=commit, PUBLIC_READ_TOKEN="read"),
            patch.object(ci, "event", return_value=pull_request_event(head=head, base=base)) as event,
            patch.object(ci, "output") as outputs,
        ):
            for fork in (False, True):
                event.return_value = pull_request_event(
                    head=head, base=base, head_repository="Fork/UnrealModFramework" if fork else ci.REPOSITORY)
                with patch.object(ci, "api", side_effect=[pr, main]) as api:
                    ci.resolve_candidate()
                    self.assertEqual(
                        [call.args[0] for call in api.call_args_list],
                        [f"/repos/{ci.REPOSITORY}/pulls/129", f"/repos/{ci.REPOSITORY}/git/ref/heads/main"],
                    )
                values = dict(call.args for call in outputs.call_args_list)
                self.assertEqual(values["commit"], commit)
                self.assertEqual(values["engine"], "false" if fork else "true")
                outputs.reset_mock()
            with patch.object(ci, "api", return_value={**pr, "merge_commit_sha": "d" * 40}):
                with self.assertRaisesRegex(ValueError, "test merge commit has changed"):
                    ci.resolve_candidate()
            outputs.assert_not_called()


class SdkReleaseTests(unittest.TestCase):
    def test_package_selection_is_specific_to_target_and_release(self):
        arm64 = {"target": "windows-arm64-game", "archive": "UE-5.6.1-Windows-arm64-Game.tar.zst"}
        index = {
            "schema_version": 1, "release": "v1.0.1", "ue_version": "5.6.1",
            "packages": [{"target": "source"}, {"target": "windows-x64-editor"}, arm64],
        }
        self.assertEqual(target.sdk_package(index, "v1.0.1", "windows-arm64-game"), arm64)
        with self.assertRaisesRegex(ValueError, "incompatible release index"):
            target.sdk_package(index, "v1.0.2", "windows-arm64-game")
        with self.assertRaisesRegex(ValueError, "exactly one SDK"):
            target.sdk_package(index, "v1.0.1", "linux-x64-game")

    def test_sdk_release_requires_immutable_published_assets(self):
        release = {
            "id": 12, "tag_name": "v1.0.1", "immutable": True, "published_at": "2026-11-28T00:00:00Z",
            "draft": False, "prerelease": False, "assets": [{"name": "v1.0.1-metadata.zip", "id": 7}],
        }
        with patch.object(target, "api", side_effect=[{"private": True}, release]):
            self.assertEqual(target.resolve_sdk_release("v1.0.1", "test"), {
                "id": 12, "assets": {"v1.0.1-metadata.zip": 7},
            })
        with patch.object(target, "api", side_effect=[{"private": True}, {**release, "immutable": False}]):
            with self.assertRaisesRegex(ValueError, "published, immutable"):
                target.resolve_sdk_release("v1.0.1", "test")


class MetadataHandoffTests(unittest.TestCase):
    candidate = "a" * 40
    environment = {
        "GITHUB_REPOSITORY": ci.REPOSITORY, "GITHUB_RUN_ID": "23", "GITHUB_RUN_ATTEMPT": "2",
        "ACTIONS_READ_TOKEN": "read",
    }

    def artifact(self, producer, attempt, artifact_id, candidate=None, expired=False):
        return {"name": f"metadata-{producer}-{candidate or self.candidate}-{attempt}",
                "id": artifact_id, "expired": expired}

    def test_arm64_game_accepts_current_x64_editor_metadata_before_editor_finishes(self):
        artifacts = [self.artifact("linux-x64-editor", 1, 10), self.artifact("linux-x64-editor", 2, 11),
                     self.artifact("windows-x64-editor", 2, 12), self.artifact("linux-x64-editor", 3, 13)]
        with (
            patch.dict(os.environ, self.environment),
            patch.object(handoff, "api", return_value={"artifacts": artifacts}) as api,
            patch.object(handoff, "output") as output,
        ):
            handoff.wait_for_metadata(self.candidate, "linux-arm64")
        output.assert_called_once_with("artifact-id", 11)
        api.assert_called_once_with(f"/repos/{ci.REPOSITORY}/actions/runs/23/artifacts?per_page=100", "read")

    def test_missing_matching_metadata_reports_the_editor_failure(self):
        artifacts = [self.artifact("windows-x64-editor", 2, 10, candidate="b" * 40),
                     self.artifact("windows-x64-editor", 1, 11, expired=True),
                     self.artifact("windows-arm64-editor", 2, 12)]
        jobs = [{"name": "Editor / Windows x86_64", "status": "completed", "conclusion": "failure"}]
        response = {"artifacts": artifacts}
        with (
            patch.dict(os.environ, self.environment),
            patch.object(handoff, "api", side_effect=[response, {"jobs": jobs}, response]),
            patch.object(handoff.time, "sleep"),
            patch.object(handoff, "output") as output,
        ):
            with self.assertRaisesRegex(ValueError, r"Windows x86_64 ended without publishing validated metadata \(failure\)"):
                handoff.wait_for_metadata(self.candidate, "windows-arm64")
        output.assert_not_called()


class ResultTests(unittest.TestCase):
    @staticmethod
    def successful_jobs():
        needs = {job: {"result": "success"} for job in ci.JOBS}
        plan = {"Editor": 2, "Game": 3}
        needs["code-quality"]["outputs"] = {"test-plan": json.dumps(plan)}
        for job, state in needs.items():
            if (kind := job.split("-", 1)[0].title()) in plan:
                total = plan[kind]
                state["outputs"] = {"tests": json.dumps({"total": total, "passed": total, "failed": 0, "not_run": 0})}
        return needs

    def test_aggregate_requires_authorization_and_each_job_result(self):
        candidate = {"engine": True, "commit": "a" * 40}
        needs = self.successful_jobs()
        needs.update({f"{kind}-macos-{arch}": {"result": "skipped"}
                      for kind in ("editor", "game") for arch in ("x64", "arm64")})
        durations = dict.fromkeys(ci.JOBS.values(), 1.5)
        with (
            patch.dict(os.environ, CI_IDENTITY=json.dumps(candidate), ACTIONS_READ_TOKEN=""),
            patch.object(ci, "job_durations", return_value=(durations, None)),
            patch.object(ci, "verify_current_candidate") as verify,
            patch.object(ci, "summary") as report,
        ):
            with patch.dict(os.environ, CI_IDENTITY=json.dumps({**candidate, "engine": False}),
                            NEEDS_JSON=json.dumps(needs)):
                self.assertEqual(ci.aggregate(), 1)
            self.assertIn("Authorized engine validation is required", "\n".join(report.call_args.args[0]))
            for state in ("skipped", "failure", "cancelled"):
                needs["game-linux-arm64"]["result"] = state
                with patch.dict(os.environ, NEEDS_JSON=json.dumps(needs)):
                    self.assertEqual(ci.aggregate(), 1)
                self.assertIn(f"| Game / Linux ARM64 | {state} |", "\n".join(report.call_args.args[0]))
            del needs["native-tools"]
            with patch.dict(os.environ, NEEDS_JSON=json.dumps(needs)):
                self.assertEqual(ci.aggregate(), 1)
            verify.assert_not_called()

            needs["native-tools"] = {"result": "success"}
            needs["game-linux-arm64"]["result"] = "success"
            with patch.dict(os.environ, NEEDS_JSON=json.dumps(needs)), patch.object(ci.time, "monotonic", side_effect=[3, 5]):
                self.assertEqual(ci.aggregate(), 0)
            verify.assert_called_once_with(candidate)
            report_text = "\n".join(report.call_args.args[0])
            self.assertIn("**Overall Result** Success", report_text)
            self.assertIn("macOS Editor and Game tests are paused.", report_text)
            self.assertIn("| **All targets** | 16 | 16 | 0 | 0 | 0 |", report_text)
            self.assertIn("**Critical Path Excluding Queue Time** 5.00 seconds", report_text)

            with patch.dict(os.environ, NEEDS_JSON=json.dumps(needs)):
                verify.side_effect = ValueError("Main has moved")
                self.assertEqual(ci.aggregate(), 1)
            self.assertIn("Main has moved", "\n".join(report.call_args.args[0]))

    def test_game_preparation_failure_gates_success(self):
        needs = self.successful_jobs()
        needs["prepare-game-linux-arm64"]["result"] = "failure"
        with (
            patch.dict(os.environ, NEEDS_JSON=json.dumps(needs), CI_IDENTITY='{"engine":true}', ACTIONS_READ_TOKEN=""),
            patch.object(ci, "job_durations", return_value=({}, None)),
            patch.object(ci, "verify_current_candidate") as verify,
            patch.object(ci, "summary") as summary,
        ):
            self.assertEqual(ci.aggregate(), 1)
            self.assertIn("| Game Prepare / Linux ARM64 | failure |", "\n".join(summary.call_args.args[0]))
            verify.assert_not_called()

    def test_test_results_gate_success_even_if_every_job_reports_success(self):
        for report, expected in (
            ({"total": 3, "passed": 1, "failed": 1, "not_run": 1}, "16 | 14 | 2 | 1 | 1"),
            ({"total": 3, "passed": 3, "failed": 1, "not_run": 0}, "16 | 13 | 3 | 0 | 3"),
            ({"total": 0, "passed": 0, "failed": 0, "not_run": 0}, "16 | 13 | 3 | 0 | 3"),
            (None, "16 | 13 | 3 | 0 | 3"),
        ):
            needs = self.successful_jobs()
            needs["game-linux-arm64"]["outputs"] = {} if report is None else {"tests": json.dumps(report)}
            with (
                self.subTest(report=report),
                patch.dict(os.environ, NEEDS_JSON=json.dumps(needs), CI_IDENTITY='{"engine":true}', ACTIONS_READ_TOKEN=""),
                patch.object(ci, "job_durations", return_value=({}, None)),
                patch.object(ci, "verify_current_candidate") as verify,
                patch.object(ci, "summary") as summary,
            ):
                self.assertEqual(ci.aggregate(), 1)
                self.assertIn(f"| **All targets** | {expected} |", "\n".join(summary.call_args.args[0]))
                verify.assert_not_called()

    def test_unknown_plan_cannot_be_reported_as_an_empty_success(self):
        needs = self.successful_jobs()
        del needs["code-quality"]["outputs"]
        issues = []
        table = "\n".join(ci.test_summary(needs, issues))
        self.assertTrue(issues)
        self.assertIn("| Game / Linux ARM64 | ? | ? | ? | ? | ? |", table)
        self.assertIn("| **All targets** | ? | ? | ? | ? | ? |", table)

    def test_target_preserves_finished_cases_and_counts_an_absent_report_as_not_run(self):
        with (
            tempfile.TemporaryDirectory() as work,
            patch.dict(os.environ, CI_TARGET="linux-arm64-game", CI_TEST_PLAN='{"Game":4}', RUNNER_TEMP=work),
            patch.object(ci, "output") as output, patch.object(ci, "summary"),
        ):
            self.assertEqual(ci.report_tests(), 1)
            self.assertEqual(json.loads(output.call_args.args[1]), {"total": 4, "passed": 0, "failed": 0, "not_run": 4})
            partial = {"total": 4, "passed": 2, "failed": 1, "not_run": 1}
            (Path(work) / "umf-test-counts.json").write_text(json.dumps(partial), encoding="utf-8")
            self.assertEqual(ci.report_tests(), 1)
            self.assertEqual(json.loads(output.call_args.args[1]), partial)

    def test_result_checks_the_live_candidate_once_and_rejects_a_moved_base(self):
        candidate = {
            "repository": ci.REPOSITORY, "pr": 129, "engine": True,
            "commit": "a" * 40, "head": "b" * 40, "base": "c" * 40,
        }
        pr = {
            "state": "open", "merge_commit_sha": candidate["commit"], "head": {"sha": candidate["head"]},
            "base": {"ref": "main", "sha": candidate["base"], "repo": {"full_name": ci.REPOSITORY}},
        }
        prefix = f"/repos/{ci.REPOSITORY}"
        reads = [(f"{prefix}/pulls/129", "read"), (f"{prefix}/git/ref/heads/main", "read")]
        event = pull_request_event(head=candidate["head"], base=candidate["base"])
        with (
            patch.dict(os.environ, CI_IDENTITY=json.dumps(candidate), PUBLIC_READ_TOKEN="read",
                       GITHUB_EVENT_NAME="pull_request", GITHUB_REF="refs/pull/129/merge",
                       GITHUB_ACTOR="contributor", GITHUB_SHA=candidate["commit"]),
            patch.object(ci, "event", return_value=event),
        ):
            base = {"object": {"sha": candidate["base"]}}
            with patch.object(ci, "api", side_effect=[pr, base]) as api:
                ci.verify_current_candidate(candidate)
                self.assertEqual([request.args for request in api.call_args_list], reads)
            with patch.object(ci, "api", side_effect=[pr, {"object": {"sha": "d" * 40}}]) as api:
                with self.assertRaisesRegex(ValueError, "Main has moved"):
                    ci.verify_current_candidate(candidate)
                self.assertEqual([request.args for request in api.call_args_list], reads)
            with patch.dict(os.environ, GITHUB_SHA="e" * 40):
                with self.assertRaisesRegex(ValueError, "does not match the current PR candidate"):
                    ci.verify_current_candidate(candidate)


if __name__ == "__main__":
    unittest.main()
