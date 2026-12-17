# Copyright (c) 2026 Nelaric Contributors
"""Discover and run the standalone Python tests for one TestSuite target."""

import ctypes
import json
import os
import re
import signal
import subprocess
import sys
import tempfile
import time
from contextlib import contextmanager, nullcontext, suppress
from ctypes import wintypes
from pathlib import Path

TEST_MODULES = (
    "UnitTests",
    "IntegrationTests",
    "FunctionalTests",
    "PerformanceTests",
    "StressTests",
    "ReliabilityTests",
    "RegressionTests",
)
# Keep repeated generation and isolated incremental build measurements available locally.
CI_EXCLUDED_TESTS = frozenset(
    {
        "PerformanceTests.Common.Generation.HeaderGeneration",
        "PerformanceTests.Common.Generation.IncrementalBuild",
    }
)
# These cases share the Blueprint authoring and host builds. BlueprintCompilation uses Runtime automation.
CI_LINUX_ONLY_TESTS = frozenset(
    {
        "FunctionalTests.Editor.Blueprint.BlueprintAPICall",
        "FunctionalTests.Editor.Blueprint.BlueprintAPIOverride",
        "FunctionalTests.Editor.Blueprint.BlueprintError",
        "FunctionalTests.Editor.Blueprint.BlueprintEvent",
        "FunctionalTests.Editor.Blueprint.BlueprintHook",
        "FunctionalTests.Editor.Blueprint.BlueprintNativeAPI",
        "FunctionalTests.Editor.Blueprint.BlueprintNativeConsistency",
        "FunctionalTests.Editor.Blueprint.BlueprintObjectView",
        "FunctionalTests.Editor.Blueprint.NativeBlueprintAPI",
        "IntegrationTests.Editor.Blueprint.BlueprintAPIExport",
        "IntegrationTests.Editor.Blueprint.BlueprintDiscovery",
        "IntegrationTests.Editor.Blueprint.BlueprintEventExport",
        "IntegrationTests.Editor.Blueprint.BlueprintHookExport",
        "IntegrationTests.Editor.Blueprint.BlueprintIdentity",
        "IntegrationTests.Editor.Blueprint.BlueprintNativeProjection",
        "IntegrationTests.Editor.Blueprint.BlueprintSnapshot",
        "PerformanceTests.Editor.API.BlueprintAPIOverhead",
    }
)
APPLE_PLATFORMS = {"Mac", "IOS"}
GENERATED_DIRECTORIES = {"binaries", "deriveddatacache", "intermediate", "saved", "__pycache__"}
TIMEOUT_SECONDS = 300
STAGE_TIMEOUTS = {
    "HostBuild": 1200,
    "AuthorSDK": 1800,
    "RuntimeAutomation": 600,
    "HostAutomation": 600,
    "PackagedGame": 600,
    "IoStoreGame": 600,
    "ArchiveGame": 900,
    "BlueprintHost": 1800,
    "BlueprintAutomation": 600,
    "IncrementalHost": 1800,
}
if sys.platform == "darwin":
    # A cold Apple host build takes longer than 20 minutes. BlueprintHost builds two independent projects.
    STAGE_TIMEOUTS["HostBuild"] = 2100
    STAGE_TIMEOUTS["BlueprintHost"] = 2 * STAGE_TIMEOUTS["HostBuild"] + STAGE_TIMEOUTS["BlueprintAutomation"]
DIAGNOSTIC_BYTES = 8192
SEPARATOR = "-" * 64

WINDOWS_START = """
import runpy
import sys
from pathlib import Path

if sys.stdin.buffer.read(1) != b"1":
    raise SystemExit("Test process could not start.")
script = sys.argv[1]
sys.argv[:] = [script]
sys.path[0] = str(Path(script).parent)
runpy.run_path(script, run_name="__main__")
"""


def check_path(path):
    if path.is_symlink() or path.resolve(strict=True) != path:
        raise ValueError(f"Linked path is outside the fixed test layout: {str(path)!r}")


def raise_walk_error(error):
    raise error


def applies_to_platform(module: str, relative: Path, ubt_platform: str) -> bool:
    """Reserve top-level Apple, Mac and IOS directories for cases requiring those targets."""
    scope = relative.parts[0]
    if scope == "Apple":
        return ubt_platform in APPLE_PLATFORMS
    if scope in APPLE_PLATFORMS:
        return scope == ubt_platform
    return ubt_platform not in APPLE_PLATFORMS or module == "RegressionTests"


def discover_tests(root, target, ubt_platform=None):
    """Return sorted Common and target cases for the selected Unreal platform.

    IDs come from relative paths. Case-folded collisions and links are
    rejected even for cases outside the platform's execution plan.
    """
    if target not in ("Editor", "Game"):
        raise ValueError(f"Unknown TestSuite target: {target}")
    if ubt_platform is None:
        ubt_platform = os.environ.get("UMF_UBT_PLATFORM", "Mac" if sys.platform == "darwin" else "")
    root = root.resolve(strict=True)
    tests = []
    seen = {}
    for module in TEST_MODULES:
        for classification in ("Common", target):
            scripts = root / "Source" / module / classification / "TestScripts"
            if not scripts.is_dir():
                raise ValueError(f"Required test directory is missing or inaccessible: {scripts}")
            check_path(scripts)
            for directory, folders, files in os.walk(scripts, onerror=raise_walk_error):
                folders[:] = [folder for folder in folders if folder.casefold() not in GENERATED_DIRECTORIES]
                python_files = [name for name in files if name.casefold().endswith(".py")]
                names = folders + python_files
                if len({name.casefold() for name in names}) != len(names):
                    raise ValueError(f"Case-insensitive test path collision in {directory}")
                for folder in folders:
                    check_path(Path(directory) / folder)
                for name in python_files:
                    script = Path(directory) / name
                    check_path(script)
                    if not script.is_file() or len(name) == 3:
                        raise ValueError(f"Invalid test script: {str(script)!r}")
                    relative = script.relative_to(scripts)
                    test_id = ".".join((module, classification, *relative.parts[:-1], name[:-3]))
                    if not test_id.isprintable():
                        raise ValueError(f"Invalid Test ID derived from {str(script)!r}")
                    key = test_id.casefold()
                    if key in seen:
                        raise ValueError(f"Duplicate Test ID {test_id!r}: {seen[key]} and {script}")
                    seen[key] = script
                    if applies_to_platform(module, relative, ubt_platform):
                        tests.append((test_id, script))
    return sorted(tests)


def discover_ci_editor_tests(root: Path, ubt_platform: str) -> list[tuple[str, Path]]:
    """Select the same Editor cases for CI planning and execution on the given target platform."""
    tests = discover_tests(root, "Editor", ubt_platform)
    excluded = CI_EXCLUDED_TESTS if ubt_platform == "Linux" else CI_EXCLUDED_TESTS | CI_LINUX_ONLY_TESTS
    return [(test_id, script) for test_id, script in tests if test_id not in excluded]


def checked_win32(result):
    if not result:
        raise ctypes.WinError(ctypes.get_last_error())
    return result


def terminate_windows_job(kernel, job):
    class Accounting(ctypes.Structure):
        _fields_ = [
            ("total_user_time", ctypes.c_int64),
            ("total_kernel_time", ctypes.c_int64),
            ("period_user_time", ctypes.c_int64),
            ("period_kernel_time", ctypes.c_int64),
            ("page_faults", wintypes.DWORD),
            ("total_processes", wintypes.DWORD),
            ("active_processes", wintypes.DWORD),
            ("terminated_processes", wintypes.DWORD),
        ]

    checked_win32(kernel.TerminateJobObject(job, 1))
    # Wait for descendants to release the temporary working directory.
    deadline = time.monotonic() + 10
    accounting = Accounting()
    job_object_basic_accounting_information = 1
    while True:
        checked_win32(
            kernel.QueryInformationJobObject(
                job, job_object_basic_accounting_information, ctypes.byref(accounting), ctypes.sizeof(accounting), None
            )
        )
        if accounting.active_processes == 0:
            return
        if time.monotonic() >= deadline:
            raise TimeoutError("The Windows test process tree did not exit within 10s.")
        time.sleep(0.01)


@contextmanager
def windows_process(script, **options):
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.CreateJobObjectW.argtypes = (ctypes.c_void_p, wintypes.LPCWSTR)
    kernel.CreateJobObjectW.restype = wintypes.HANDLE
    kernel.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.AssignProcessToJobObject.argtypes = (wintypes.HANDLE, wintypes.HANDLE)
    kernel.TerminateJobObject.argtypes = (wintypes.HANDLE, wintypes.UINT)
    kernel.QueryInformationJobObject.argtypes = (
        wintypes.HANDLE,
        ctypes.c_int,
        ctypes.c_void_p,
        wintypes.DWORD,
        wintypes.LPDWORD,
    )
    kernel.CloseHandle.argtypes = (wintypes.HANDLE,)

    job = checked_win32(kernel.CreateJobObjectW(None, None))
    try:
        # The interpreter waits until it belongs to the job before running the script.
        with subprocess.Popen(
            [sys.executable, "-c", WINDOWS_START, str(script)], stdin=subprocess.PIPE, **options
        ) as process:
            assigned = False
            try:
                process_set_quota_and_terminate = 0x0100 | 0x0001
                handle = checked_win32(kernel.OpenProcess(process_set_quota_and_terminate, False, process.pid))
                try:
                    checked_win32(kernel.AssignProcessToJobObject(job, handle))
                    assigned = True
                finally:
                    kernel.CloseHandle(handle)
                process.stdin.write(b"1")
                process.stdin.close()
                yield process
            finally:
                try:
                    if assigned:
                        terminate_windows_job(kernel, job)
                finally:
                    if process.poll() is None:
                        process.kill()
    finally:
        kernel.CloseHandle(job)


@contextmanager
def isolated_process(script, **options):
    if os.name == "nt":
        with windows_process(script, **options) as process:
            yield process
        return

    with subprocess.Popen(
        [sys.executable, str(script)], stdin=subprocess.DEVNULL, start_new_session=True, **options
    ) as process:
        try:
            yield process
        finally:
            with suppress(ProcessLookupError):
                os.killpg(process.pid, signal.SIGKILL)


def diagnostic(stream):
    size = stream.seek(0, os.SEEK_END)
    stream.seek(0)
    if size <= DIAGNOSTIC_BYTES:
        data = stream.read()
    else:
        half = DIAGNOSTIC_BYTES // 2
        head = stream.read(half)
        stream.seek(-half, os.SEEK_END)
        data = head + b"\n... output omitted ...\n" + stream.read()
    return data.decode("utf-8", errors="replace").replace("\r\n", "\n").rstrip()


class PreparationRequested(Exception):
    pass


def preparation_timeout(stage):
    if re.fullmatch(r"ModFixture-(?:Pak|IoStore)-[A-Za-z][A-Za-z0-9_]{0,63}", stage):
        return 900
    return STAGE_TIMEOUTS.get(stage)


@contextmanager
def test_directory():
    directory = tempfile.TemporaryDirectory(prefix="umf-test-")
    try:
        yield directory.name
    finally:
        # Windows can briefly hold an executable after the test process tree has exited.
        deadline = time.monotonic() + 5
        while True:
            try:
                directory.cleanup()
                break
            except OSError as error:
                if os.name != "nt" or getattr(error, "winerror", None) not in (32, 33) or time.monotonic() >= deadline:
                    raise
                time.sleep(0.2)


def run_test(script, environment, timeout=TIMEOUT_SECONDS):
    """Run one case in a fresh directory with a private process tree.

    Preparation, not-run and cancellation require both the matching exit
    code and a valid marker. A preparation request releases this attempt's
    process tree before its shared stage can run.
    """
    check_path(script)
    with tempfile.TemporaryFile() as stdout, tempfile.TemporaryFile() as stderr:
        reason = ""
        result = "passed"
        started = False
        try:
            with test_directory() as work:
                with isolated_process(script, cwd=work, env=environment, stdout=stdout, stderr=stderr) as process:
                    started = True
                    try:
                        status = process.wait(timeout=timeout)
                        if status:
                            reason = f"Python exited with code {status}."
                            result = "failed"
                            request = Path(work) / ".umf-prepare"
                            if status == 76 and request.is_file():
                                stage = request.read_text(encoding="utf-8")
                                if preparation_timeout(stage) is not None:
                                    raise PreparationRequested(stage)
                            for code, marker, outcome in (
                                (77, ".umf-not-run", "not_run"),
                                (78, ".umf-cancelled", "cancelled"),
                            ):
                                if status == code and (record := Path(work) / marker).is_file():
                                    detail = record.read_text(encoding="utf-8").strip()
                                    if detail:
                                        reason, result = detail, outcome
                                    break
                    except subprocess.TimeoutExpired:
                        reason = f"Timed out after {timeout}s."
                        result = "failed"
        except OSError as error:
            reason = f"{reason} Could not complete the test process: {error}".strip()
            result = "failed" if started else "not_run"
        return reason, result, diagnostic(stdout), diagnostic(stderr) if reason else ""


def run_with_preparation(script, environment, timeout=TIMEOUT_SECONDS, ancestors=()):
    """Retry a case after shared preparation, charging only case time.

    Preparation uses its own stage budget. Reject repeated stages or cycles.
    """
    attempted = set(ancestors)
    elapsed = 0.0
    while True:
        if elapsed >= timeout:
            return f"Timed out after {timeout}s.", "failed", "", "", elapsed
        start = time.monotonic()
        try:
            result = run_test(script, environment, timeout - elapsed)
            return (*result, elapsed + (time.monotonic() - start))
        except PreparationRequested as request:
            elapsed += time.monotonic() - start
            stage = request.args[0]
            if stage in attempted:
                raise ValueError(f"Repeated preparation request for {stage} in {script}")
            attempted.add(stage)
            prepare(stage, environment, (*ancestors, stage))


def prepare(stage, environment, ancestors):
    run_dir = Path(environment["_UMF_TEST_RUN"])
    script = Path(environment["UMF_TESTSUITE_ROOT"]) / "Source/Infrastructure/Python/Prepare.py"
    timeout = preparation_timeout(stage)
    if timeout is None:
        raise ValueError(f"Unknown preparation stage {stage}")
    print(f"Preparing {stage} (limit {timeout}s)", flush=True)
    elapsed = 0.0
    try:
        reason, result, stdout, stderr, elapsed = run_with_preparation(
            script, {**environment, "_UMF_PREPARATION": stage}, timeout, ancestors
        )
    except (OSError, ValueError, RuntimeError) as error:
        reason, result, stdout, stderr = str(error), "failed", "", ""
    print(f"{stage}: {reason or 'Ready'} ({elapsed:.3f}s)", flush=True)
    for contents in (stdout, stderr):
        if contents:
            print(contents)
    if reason.startswith("Timed out"):
        logs = [run_dir / "host-build.log"] if stage == "HostBuild" else []
        if stage in {"RuntimeAutomation", "HostAutomation", "BlueprintAutomation"}:
            directory = run_dir / f"Automation-{stage.removesuffix('Automation')}"
            report = directory / "Report/index.json"
            print(f"{stage} wrote an automation report: {report.is_file()}")
            # A timed-out editor never returns to run_automation to print its captured output.
            logs = [directory / "Process.log", directory / "Editor.log"]
        for log in logs:
            if log.is_file() and log.stat().st_size:
                with log.open("rb") as stream:
                    print(f"{log.name}\n{diagnostic(stream)}")
                break
    state = {"passed": "ready", "cancelled": "cancelled"}.get(result, "failed")
    (run_dir / f"{stage}.{state}").write_text(reason, encoding="utf-8")


def record_counts(counts, environment):
    """Replace the report so CI can read the last complete case counts."""
    if filename := environment.get("_UMF_TEST_REPORT"):
        path = Path(filename)
        temporary = path.with_suffix(".tmp")
        temporary.write_text(json.dumps(counts), encoding="utf-8")
        temporary.replace(path)


def main(root, target):
    if len(sys.argv) != 1:
        print(f"Run{target}Test.py does not accept command-line arguments.", file=sys.stderr)
        return 2

    print(SEPARATOR, flush=True)
    try:
        if target == "Editor" and os.environ.get("CI_TARGET", "").endswith("-editor"):
            tests = discover_ci_editor_tests(root, os.environ["UMF_UBT_PLATFORM"])
        else:
            tests = discover_tests(root, target)
    except (KeyError, OSError, ValueError, RuntimeError) as error:
        print(f"{target} TestSuite: Discovery failed: {error}")
        print(SEPARATOR)
        return 1

    # UE reads this in editor processes, including those spawned indirectly by build tools.
    # Unix and Apple replace hyphens with underscores when reading UE environment variables.
    editor_args = "UE-CmdLineArgs" if os.name == "nt" else "UE_CmdLineArgs"
    environment = {
        **os.environ,
        editor_args: f"{os.environ.get(editor_args, '')} -NullRHI -NoShaderCompile".strip(),
        "UMF_TEST_TARGET": target,
        "UMF_TESTSUITE_ROOT": str(root),
        "PYTHONPATH": os.pathsep.join(filter(None, (str(root), os.environ.get("PYTHONPATH")))),
        "PYTHONIOENCODING": "utf-8",
        "PYTHONDONTWRITEBYTECODE": "1",
    }
    print(f"{target} TestSuite: Total: {len(tests)}", flush=True)
    counts = {"total": len(tests), "passed": 0, "failed": 0, "not_run": len(tests), "cancelled": 0}
    record_counts(counts, environment)
    prepared = os.environ.get(f"UMF_TEST_{target.upper()}_WORKSPACE")
    test_workspace = nullcontext(prepared) if prepared else tempfile.TemporaryDirectory(prefix="umf-test-run-")
    with test_workspace as work:
        environment["_UMF_TEST_RUN"] = str(Path(work).resolve(strict=True))
        run_tests(tests, environment, counts)
        preparation_failed = any(Path(work).glob("*.failed"))
    errors = counts["failed"] + counts["not_run"]
    print(
        f"{target} TestSuite: Total: {counts['total']}, Passed: {counts['passed']}, "
        f"Errors: {errors} (Failed: {counts['failed']}, Not run: {counts['not_run']}), "
        f"Cancelled: {counts['cancelled']}",
        flush=True,
    )
    print(SEPARATOR)
    return int(preparation_failed or errors != 0)


def run_tests(tests, environment, counts):
    for index, (test_id, script) in enumerate(tests, 1):
        try:
            reason, result, stdout, stderr, elapsed = run_with_preparation(script, environment)
        except (OSError, ValueError, RuntimeError) as error:
            reason, result, stdout, stderr, elapsed = f"Could not execute {script}: {error}", "not_run", "", "", 0.0
        # An infrastructure failure leaves the case in its initial not-run bucket.
        if result != "not_run":
            counts["not_run"] -= 1
            counts[result] += 1
        record_counts(counts, environment)
        label = result.replace("_", " ").capitalize()
        print(f"[{index}/{len(tests)}] {test_id}: {label} ({elapsed:.3f}s)", flush=True)
        if reason:
            print(f"  {reason}")
            for label, contents in (("stdout", stdout), ("stderr", stderr)):
                if contents and contents != reason:
                    print(f"  {label}:\n{contents}")
        elif stdout:
            print(stdout)
