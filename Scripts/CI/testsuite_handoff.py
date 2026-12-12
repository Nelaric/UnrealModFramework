# Copyright (c) 2026 Nelaric Contributors
"""Transfer Editor artifacts and prepared Game objects within a Development CI run."""

import os
import subprocess
import sys
import time
from pathlib import Path

from development import PLATFORMS, api, is_digest, json_object, output, require, write_json
from game_checkpoint import (
    LINK_TYPES,
    NATIVE_OBJECTS,
    ActionGraph,
    file_sha,
    inventory,
    project_inputs,
    restore_objects,
    save_actions,
    validate_actions,
    verify_inventory,
    verify_pch_objects,
)


def metadata_producer(platform):
    return platform if platform.startswith("macos-") else platform.split("-", 1)[0] + "-x64"


def attach_prerequisite_files(actions):
    by_id = {action["Id"]: action for action in actions}
    links = [action["Id"] for action in actions if action["Type"] == "Link"]
    for action in actions:
        predecessors = list(action["PrerequisiteActions"])
        if action["Type"] == "PostBuildStep":
            predecessors.extend(links)
        paths = dict.fromkeys(action.get("PrerequisiteItems", []))
        for predecessor in predecessors:
            produced = by_id[predecessor]["ProducedItems"]
            require(produced, f"UBT prerequisite action {predecessor} has no output files.")
            paths.update(dict.fromkeys(produced))
        action["PrerequisiteItems"] = list(paths)


def wait_for_editor_artifact(candidate, target, kind):
    repository = os.environ["GITHUB_REPOSITORY"]
    run_id = os.environ["GITHUB_RUN_ID"]
    attempt = int(os.environ["GITHUB_RUN_ATTEMPT"])
    token = os.environ["ACTIONS_READ_TOKEN"]
    producer = metadata_producer(target)
    job = f"Editor / {PLATFORMS[producer][0]}"
    workflow = f"/repos/{repository}/actions/runs/{run_id}"
    label = {"metadata": "metadata", "test-inputs": "test inputs"}[kind]
    prefix = f"{kind}-{producer}-editor-{candidate}-"
    deadline = time.monotonic() + 60 * 60
    producer_conclusion = None
    print(f"Waiting for validated {label} from {job}.", flush=True)
    while time.monotonic() < deadline:
        artifacts = api(f"{workflow}/artifacts?per_page=100", token)["artifacts"]
        matches = {}
        for artifact in artifacts:
            name = artifact["name"]
            if artifact["expired"] or not name.startswith(prefix):
                continue
            suffix = name.removeprefix(prefix)
            if suffix.isdecimal() and 1 <= int(suffix) <= attempt:
                require(int(suffix) not in matches, f"Ambiguous Editor {label} for run attempt {suffix}.")
                matches[int(suffix)] = artifact["id"]
        if matches:
            artifact_id = matches[max(matches)]
            print(f"Found validated {label} artifact {artifact_id} from {job}.", flush=True)
            output("artifact-id", artifact_id)
            return
        require(
            producer_conclusion is None, f"{job} ended without publishing validated {label} ({producer_conclusion})."
        )
        jobs = api(f"{workflow}/jobs?per_page=100", token)["jobs"]
        producer_job = next((item for item in jobs if item["name"] == job), None)
        if producer_job and producer_job["status"] == "completed":
            producer_conclusion = producer_job["conclusion"]
        time.sleep(20)
    raise TimeoutError(f"Timed out waiting for validated {label} from {job}.")


class TestSuiteHandoff:
    """Transfers verified metadata and Game checkpoints within one CI run.

    The envelope binds the target to its candidate, SDK and engine. Resume
    checks the files and input identities before reusing the checkpoint.
    """

    def __init__(self, build, platform, candidate, release, engine_commit):
        require(
            is_digest(candidate, 40) and is_digest(engine_commit, 40), "Invalid source or engine commit for CI handoff."
        )
        self.build = build
        self.platform = platform
        self.producer = metadata_producer(platform)
        self.candidate = candidate
        self.engine_commit = engine_commit
        self.release = release
        self.workspace = build.work / "test-run"
        self.host = self.workspace / "Host" / build.project.name
        self.metadata = build.work / "metadata"
        self.bundle = self.metadata / "bundle"
        self.checkpoint = build.work / "checkpoint"

    @property
    def host_target(self):
        return self.host.parent / "Intermediate/ModTools/ModHeaderTool/HostTargets" / self.build.variant

    def run_metadata(self, command, *options):
        build = self.build
        subprocess.run(
            build.modtool_build(
                command,
                "--engine",
                build.engine,
                "--project",
                self.host,
                "--target",
                build.target,
                "--platform",
                build.ubt_platform,
                "--architecture",
                build.architecture,
                "--source-commit",
                self.candidate,
                "--engine-commit",
                self.engine_commit,
                *options,
            ),
            cwd=self.host.parent,
            env=build.environment,
            check=True,
        )

    def stage_host(self):
        self.workspace.mkdir()
        suite = self.build.suite
        environment = {
            **self.build.environment,
            "PYTHONPATH": str(suite),
            "UMF_TESTSUITE_ROOT": str(suite),
            "UMF_TEST_TARGET": self.build.target_type,
            "_UMF_TEST_RUN": str(self.workspace),
            "_UMF_PREPARATION": "HostSources",
        }
        subprocess.run(
            [sys.executable, suite / "Source/Infrastructure/Python/Prepare.py"], cwd=suite, env=environment, check=True
        )

    def identity(self, target):
        """Return the identity shared by the producer envelope and consumers."""
        return {
            "run": os.environ["GITHUB_RUN_ID"],
            "candidate": self.candidate,
            "target": target,
            "configuration": self.build.configuration,
            "sdk_release": self.release,
            "engine_commit": self.engine_commit,
        }

    def metadata_input_options(self):
        return ["--configuration", self.build.configuration, "--metadata-bundle", self.bundle]

    def export_metadata(self):
        require(
            self.build.target_type == "Editor" and self.platform == self.producer,
            "Only the assigned Editor can publish metadata.",
        )
        self.stage_host()
        self.metadata.mkdir()
        self.build.run_ubt("-MhtBootstrap", f"-Log={self.metadata / 'editor-bootstrap.log'}", project=self.host)
        self.run_metadata("prepare-metadata", "--phase", "export", "--output", self.bundle)
        self.run_metadata("validate-metadata", *self.metadata_input_options())
        write_json(
            self.metadata / "envelope.json",
            {
                "identity": self.identity(self.producer + "-editor"),
                "files": inventory(self.bundle),
            },
        )

    def graph(self, phase):
        path = self.build.work / (phase + "-graph.json")
        options = [f"-WriteOutdatedActions={path}", f"-Log={self.build.work / (phase + '-ubt.log')}"]
        if self.build.ubt_platform == "Win64":
            options.append("-Deterministic")
        environment = {}
        if phase == "prepare":
            options.append("-UmfPrepareGame")
        else:
            inputs = self.host_target / "Metadata"
            require((inputs / "bundle.sha256").is_file(), "Import verified Editor metadata before resuming Game.")
            environment["UMF_METADATA_INPUTS"] = str(inputs)
        self.build.run_ubt(*options, project=self.host, environment=environment)
        rules = json_object(self.host_target / "Target.json")["target"]
        fields = ("type", "linkType", "name", "platform", "configuration", "architecture")
        require(
            tuple(rules[field] for field in fields) == ("Game", "Monolithic", *self.build.variant.parts),
            "Game checkpointing requires the selected monolithic target.",
        )
        document = json_object(path)
        actions = document["Actions"]
        # ExecuteMode restores dependencies by matching prerequisite and produced file paths.
        attach_prerequisite_files(actions)
        receipts = [
            item
            for action in actions
            if action["Type"] == "WriteMetadata"
            for item in action["ProducedItems"]
            if item.endswith(".target")
        ]
        require(len(receipts) == 1, "The Game action graph must produce exactly one UBT target receipt.")
        target_manifest = self.build.work / f"{phase}-target.json"
        self.build.run_ubt(
            "-Mode=JsonExport",
            f"-OutputFile={target_manifest}",
            f"-Log={self.build.work / (phase + '-target-ubt.log')}",
            project=self.host,
        )
        modules = json_object(target_manifest)["Modules"]
        project_source = self.host.parent / "Source"
        document["umf"] = {
            "engine": str(self.build.engine),
            # TestSuite modules can include generated views. ModAPI owns the Blueprint bindings.
            "modules": {
                name: module["Directory"]
                for name, module in modules.items()
                if (
                    Path(module["Directory"]).is_relative_to(project_source)
                    or name == "ModAPI"
                    or "UMF_CPP_EXPORT_MODULE=1" in module.get("PublicDefinitions", ())
                )
            },
            "targetReceipt": receipts[0],
            "contexts": str(self.host_target / "watch.json"),
        }
        return ActionGraph(document, self.host.parent)

    def execute_actions(self, graph, selected, name):
        def execute(path):
            # UBT writes a structured JSON log beside its text log.
            log = path.with_name(path.stem + "-ubt.log")
            self.build.run_ubt(
                "-Mode=Execute",
                f"-Actions={path}",
                f"-Log={log}",
                project=self.host,
                environment={"ISBUILDMACHINE" if os.name == "nt" else "IsBuildMachine": "1"},
            )

        graph.execute(selected, self.build.work / name, execute)
        graph.check_outputs(selected)

    def checkpoint_identity(self):
        return {
            **self.identity(self.platform + "-game"),
            "source": project_inputs(self.build.suite),
            "toolchain": file_sha(self.build.work / "toolchain.json"),
        }

    def prepare_game(self):
        require(self.build.target_type == "Game", "Game preparation requires a Game target.")
        self.stage_host()
        graph = self.graph("prepare")
        early, deferred = graph.without_metadata()
        require(early and deferred, "Expected both independent and Metadata-dependent Game work.")
        print(f"Game Prepare will execute {len(early)} of {len(graph.actions)} actions.", flush=True)
        self.execute_actions(graph, early, "preparation-actions.json")
        self.checkpoint.mkdir()
        actions = save_actions(graph, self.checkpoint)
        files = inventory(self.checkpoint)
        counts = validate_actions(actions, files)
        write_json(
            self.checkpoint / "manifest.json",
            {
                "schemaVersion": 1,
                "identity": self.checkpoint_identity(),
                "actions": actions,
                "files": files,
            },
        )
        print(
            f"Prepared {counts['completed_actions']} Game actions. {counts['pending_actions']} await metadata or linking.",
            flush=True,
        )

    def resume_game(self):
        self.stage_host()
        checkpoint = json_object(self.checkpoint / "manifest.json")
        require(
            checkpoint["schemaVersion"] == 1 and checkpoint["identity"] == self.checkpoint_identity(),
            "The Game checkpoint belongs to a different candidate, SDK, target or toolchain.",
        )
        files = verify_inventory(self.checkpoint, checkpoint["files"])
        require(
            all(name.startswith("objects/") for name in files), "Game checkpoint contains unexpected payload files."
        )
        validate_actions(checkpoint["actions"], files)

        metadata = json_object(self.metadata / "envelope.json")
        require(
            metadata["identity"] == self.identity(self.producer + "-editor")
            and metadata["files"] == inventory(self.bundle)
            and metadata["files"],
            "Editor metadata belongs to a different candidate or has failed integrity verification.",
        )
        self.run_metadata("validate-metadata", *self.metadata_input_options())
        self.run_metadata("import-metadata", *self.metadata_input_options())
        graph = self.graph("resume")
        actions = checkpoint["actions"]
        remaining, reused, replayed = restore_objects(graph, self.checkpoint, actions)
        compile_actions, link_actions = graph.partition(
            lambda _, action: "link" if action["Type"] in LINK_TYPES else None
        )
        require(
            any(graph.actions[key]["Type"] == "Link" for key in remaining.intersection(link_actions)),
            "The resumed Game graph has no pending native link action.",
        )
        pending_compile = remaining & compile_actions
        self.execute_actions(graph, pending_compile, "resume-compile.json")
        self.record_hook_objects(graph, pending_compile)
        verify_pch_objects(graph, actions)
        self.execute_actions(graph, remaining.intersection(link_actions), "resume-link.json")
        self.verify_game(graph)
        write_json(
            self.build.work / "game-host.json",
            {
                "workspace": str(self.workspace),
                "metadata": str(self.bundle),
                "commit": self.candidate,
                "engineCommit": self.engine_commit,
            },
        )
        print(f"Linked Game with {reused} restored actions and {replayed} replayed local actions.", flush=True)

    def record_hook_objects(self, graph, compiled):
        objects = []
        for key in sorted(compiled):
            action = graph.actions[key]
            _, marker, generated_hash = action["CommandVersion"].rpartition(" HookSource=")
            if marker:
                outputs = [path for path in graph.outputs[key].values() if path.suffix.lower() in NATIVE_OBJECTS]
                require(
                    len(outputs) == 1 and is_digest(generated_hash),
                    f"Invalid Hook object evidence from {action['StatusDescription']}.",
                )
                obj = outputs[0].resolve(strict=True)
                objects.append({"generatedHash": generated_hash, "object": str(obj), "objectHash": file_sha(obj)})
        require(objects, "The resumed Game did not compile the generated Hook source.")
        write_json(self.workspace / "HookObjects.json", {"objects": objects})

    def verify_game(self, graph):
        build = self.build
        evidence = graph.document["umf"]
        receipt = Path(evidence["targetReceipt"]).resolve(strict=True)
        contexts = Path(evidence["contexts"]).resolve(strict=True)
        require(
            all(path.is_relative_to(self.host.parent) for path in (receipt, contexts)),
            "The resumed Game receipts must belong to the prepared TestSuite host.",
        )
        subprocess.run(
            build.modtool_build("finalize-target", "--contexts", contexts, "--target-receipt", receipt),
            cwd=self.host.parent,
            env=build.environment,
            check=True,
        )
        target = json_object(receipt)
        expected = {
            "TargetName": build.target,
            "TargetType": "Game",
            "Platform": build.ubt_platform,
            "Architecture": build.architecture,
            "Configuration": build.configuration,
        }
        require(
            all(target.get(key) == value for key, value in expected.items()),
            "The linked Game receipt has a different target.",
        )
        require(
            (receipt.parent / target["Project"]).resolve() == self.host.resolve(),
            "The linked Game receipt belongs to a different project.",
        )
        launch = target["Launch"]
        require(
            launch.startswith("$(ProjectDir)/")
            and any(row["Path"] == launch and row["Type"] == "Executable" for row in target["BuildProducts"]),
            "The Game receipt has no recorded project launch binary.",
        )
        binary = (self.host.parent / launch.removeprefix("$(ProjectDir)/")).resolve(strict=True)
        require(
            binary.is_relative_to(self.host.parent) and binary.is_file(), "The Game launch binary is outside the host."
        )
        build.inspect_binary(binary, "Executable")
