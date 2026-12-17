# Copyright (c) 2026 Nelaric Contributors
"""Assign Editor cases to builds that already provide their required fixtures."""

from build_matrix import EDITOR_JOBS
from common import require

WINDOWS = "editor-windows-x64"
HOST = "editor-windows-host"
LINUX = "editor-linux-x64"
BLUEPRINT = "editor-linux-blueprint"
MAC = "editor-macos-arm64"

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
    "FunctionalTests.Editor.Lifecycle",
    "FunctionalTests.Editor.Service",
    "PerformanceTests.Editor.Registry",
    "ReliabilityTests.Editor.API",
    "ReliabilityTests.Editor.Packages",
    "StressTests.Editor.Native",
    "StressTests.Editor.Registry",
    "UnitTests.Common.Exports",
    "UnitTests.Common.Packaging",
    "UnitTests.Editor.Native",
}
HOST_GROUPS = {
    "FunctionalTests.Editor.API",
    "IntegrationTests.Common.Generation",
    "IntegrationTests.Editor.Host",
    "IntegrationTests.Editor.Packaging",
    "PerformanceTests.Editor.API",
    "ReliabilityTests.Common.Generation",
    "ReliabilityTests.Editor.Packaging",
    "StressTests.Editor.API",
    "StressTests.Editor.Service",
    "UnitTests.Common.Contract",
}
# A subset of otherwise ordinary Runtime groups exercises the generated host.
HOST_CASES = {
    "FunctionalTests.Editor.Lifecycle.CallerRevocation",
    "FunctionalTests.Editor.Lifecycle.GameInstanceIsolation",
    "FunctionalTests.Editor.Lifecycle.PlayerIsolation",
    "FunctionalTests.Editor.Lifecycle.PlayerRemoval",
    "FunctionalTests.Editor.Lifecycle.WorldTransition",
    "FunctionalTests.Editor.Service.ServiceInvocation",
    "FunctionalTests.Editor.Service.ServicePermission",
    "ReliabilityTests.Editor.API.CrossPlayerAccess",
    "ReliabilityTests.Editor.API.PermissionRevocation",
}
# FullView needs both the unmodified Editor and the generated host.
LINUX_CASES = {
    "FunctionalTests.Editor.API.APIFullView",
    "IntegrationTests.Common.Generation.IncrementalGeneration",
    "IntegrationTests.Common.Generation.RemovedDeclaration",
}


def jobs_for(test_id: str) -> tuple[str, ...]:
    """Select one owner for portable behavior and all applicable hosts for platform checks."""
    group = test_id.rsplit(".", 1)[0]
    if test_id in LOCAL_BENCHMARKS:
        return ()
    if test_id in BASE_CASES:
        return WINDOWS, LINUX, MAC
    if test_id in NATIVE_HOST_CASES:
        return HOST, LINUX
    if test_id == "IntegrationTests.Editor.Blueprint.BlueprintCompilation":
        return WINDOWS, LINUX
    if group in {"FunctionalTests.Editor.Blueprint", "IntegrationTests.Editor.Blueprint"}:
        return (BLUEPRINT,)
    if test_id == "PerformanceTests.Editor.API.BlueprintAPIOverhead":
        return (BLUEPRINT,)
    if test_id in LINUX_CASES:
        return (LINUX,)
    if test_id in HOST_CASES or group in HOST_GROUPS:
        return (HOST,)
    if group in WINDOWS_GROUPS:
        return (WINDOWS,)
    if group in MAC_GROUPS or test_id == "RegressionTests.Editor.Save.ReferencedOptionalModMissing":
        return (MAC,)
    # Linux has both the base Editor and generated host for new portable cases.
    return (LINUX,)


def editor_plan(catalog: dict, *, separate_jobs: bool) -> dict[str, list[str]]:
    """Produce the job manifests passed to the runner, UE Automation and the result gate."""
    plan = {key: [] for key in EDITOR_JOBS}
    for test_id in sorted(catalog):
        scope = test_id.split(".", 3)[2]
        owners = (MAC,) if scope in {"Apple", "Mac"} else jobs_for(test_id)
        for job in owners:
            plan[job].append(test_id)
    for job, cases in plan.items():
        require(cases, f"No Editor tests planned for {job}")
    # The SDK issuer runs the base branch revision. Keep all cases on their
    # original hosts while the new job names are being registered on main.
    if not separate_jobs:
        plan[WINDOWS].extend(plan.pop(HOST))
        plan[LINUX].extend(plan.pop(BLUEPRINT))
    return plan
