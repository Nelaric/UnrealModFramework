# Copyright (c) 2026 Nelaric Contributors
"""Assign Editor cases to builds that already provide their required fixtures."""

from build_matrix import EDITORS
from common import require

WINDOWS = "windows-x64-editor"
LINUX = "linux-x64-editor"
MAC = "macos-arm64-editor"

LOCAL_BENCHMARKS = {
    "PerformanceTests.Common.Generation.HeaderGeneration",
    "PerformanceTests.Common.Generation.IncrementalBuild",
}

# These cases inspect real platform outputs or exercise native OS behavior.
BASE_CASES = {
    "IntegrationTests.Common.Generation.UHTExporterRegistration",
    "UnitTests.Common.Contract.PublicHeader",
    "UnitTests.Editor.Files.DirectoryWatcher",
}
NATIVE_HOST_CASES = {
    "FunctionalTests.Common.API.APIPrivateMember",
    "IntegrationTests.Common.Generation.CompileVerification",
    "IntegrationTests.Common.Generation.NativeCallingTable",
    "IntegrationTests.Editor.Host.NativeContextBridge",
    "IntegrationTests.Editor.SDK.ActiveEditorValidation",
    "PerformanceTests.Editor.API.NativeABIOverhead",
    "ReliabilityTests.Common.Generation.SDKPrivateDependency",
    "UnitTests.Common.Contract.ScalarABI",
    "UnitTests.Common.Contract.StructureABI",
}

# Keep groups together. The roughly 3:4:1 split favors Linux for portable cases
# and only uses the existing Runtime automation process on Apple.
MAC_GROUPS = {
    "FunctionalTests.Editor.Save",
    "ReliabilityTests.Editor.Save",
    "UnitTests.Editor.Packages",
    "UnitTests.Editor.Registry",
}
WINDOWS_GROUPS = {
    "FunctionalTests.Editor.API",
    "FunctionalTests.Editor.Lifecycle",
    "FunctionalTests.Editor.Service",
    "IntegrationTests.Common.Generation",
    "IntegrationTests.Editor.Host",
    "IntegrationTests.Editor.Packaging",
    "PerformanceTests.Editor.API",
    "PerformanceTests.Editor.Registry",
    "ReliabilityTests.Common.Generation",
    "ReliabilityTests.Editor.API",
    "ReliabilityTests.Editor.Packages",
    "ReliabilityTests.Editor.Packaging",
    "StressTests.Editor.API",
    "StressTests.Editor.Native",
    "StressTests.Editor.Registry",
    "StressTests.Editor.Service",
    "UnitTests.Common.Contract",
    "UnitTests.Common.Exports",
    "UnitTests.Common.Packaging",
    "UnitTests.Editor.Native",
}
# Keep all cases that trigger BlueprintHost on Linux, including the API benchmark.
LINUX_CASES = {
    "FunctionalTests.Editor.API.APIFullView",
    "IntegrationTests.Common.Generation.IncrementalGeneration",
    "IntegrationTests.Common.Generation.RemovedDeclaration",
    "PerformanceTests.Editor.API.BlueprintAPIOverhead",
}


def targets_for(test_id: str) -> tuple[str, ...]:
    """Select one owner for portable behavior and all applicable hosts for platform checks."""
    group = test_id.rsplit(".", 1)[0]
    if test_id in LOCAL_BENCHMARKS:
        return ()
    if test_id in BASE_CASES:
        return WINDOWS, LINUX, MAC
    if test_id in NATIVE_HOST_CASES:
        return WINDOWS, LINUX
    if test_id == "IntegrationTests.Editor.Blueprint.BlueprintCompilation":
        return WINDOWS, LINUX
    if test_id in LINUX_CASES:
        return (LINUX,)
    if group in WINDOWS_GROUPS:
        return (WINDOWS,)
    if group in MAC_GROUPS or test_id == "RegressionTests.Editor.Save.ReferencedOptionalModMissing":
        return (MAC,)
    # Linux owns the isolated Blueprint fixture and new portable cases.
    return (LINUX,)


def editor_plan(catalog: dict) -> dict[str, list[str]]:
    """Produce the three manifests passed to the runner, UE Automation and the result gate."""
    plan = {f"{key}-editor": [] for key in EDITORS}
    for test_id in sorted(catalog):
        scope = test_id.split(".", 3)[2]
        owners = (MAC,) if scope in {"Apple", "Mac"} else targets_for(test_id)
        for job in owners:
            plan[job].append(test_id)
    for job, cases in plan.items():
        require(cases, f"No Editor tests planned for {job}")
    return plan
