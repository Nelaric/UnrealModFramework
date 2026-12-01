# Copyright (c) 2026 Nelaric Contributors
"""Discover and run the standalone Python tests for one TestSuite target."""

import ctypes
import os
import signal
import subprocess
import sys
import tempfile
import time
from contextlib import contextmanager, suppress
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
GENERATED_DIRECTORIES = {"binaries", "deriveddatacache", "intermediate", "saved", "__pycache__"}
TIMEOUT_SECONDS = 300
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


def discover_tests(root, target):
    if target not in ("Editor", "Game"):
        raise ValueError(f"Unknown TestSuite target: {target}")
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
                    tests.append((test_id, script))
    return sorted(tests)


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
        checked_win32(kernel.QueryInformationJobObject(job, job_object_basic_accounting_information,
                                                       ctypes.byref(accounting), ctypes.sizeof(accounting), None))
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
    kernel.QueryInformationJobObject.argtypes = (wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p,
                                                 wintypes.DWORD, wintypes.LPDWORD)
    kernel.CloseHandle.argtypes = (wintypes.HANDLE,)

    job = checked_win32(kernel.CreateJobObjectW(None, None))
    try:
        # The interpreter waits until it belongs to the job before running the script.
        with subprocess.Popen([sys.executable, "-c", WINDOWS_START, str(script)],
                              stdin=subprocess.PIPE, **options) as process:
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

    with subprocess.Popen([sys.executable, str(script)], stdin=subprocess.DEVNULL,
                          start_new_session=True, **options) as process:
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


def run_test(script, environment):
    check_path(script)
    with tempfile.TemporaryFile() as stdout, tempfile.TemporaryFile() as stderr:
        reason = ""
        try:
            with tempfile.TemporaryDirectory(prefix="umf-test-") as work:
                with isolated_process(script, cwd=work, env=environment, stdout=stdout, stderr=stderr) as process:
                    try:
                        status = process.wait(timeout=TIMEOUT_SECONDS)
                        if status:
                            reason = f"Python exited with code {status}."
                    except subprocess.TimeoutExpired:
                        reason = f"Timed out after {TIMEOUT_SECONDS}s."
        except OSError as error:
            reason = f"{reason} Could not complete the test process: {error}".strip()
        return reason, diagnostic(stdout), diagnostic(stderr) if reason else ""


def main(root, target):
    if len(sys.argv) != 1:
        print(f"Run{target}Test.py does not accept command-line arguments.", file=sys.stderr)
        return 2

    print(SEPARATOR, flush=True)
    try:
        tests = discover_tests(root, target)
    except (OSError, ValueError, RuntimeError) as error:
        print(f"{target} TestSuite: Discovery failed: {error}")
        print(SEPARATOR)
        return 1

    environment = {
        **os.environ,
        "UMF_TEST_TARGET": target,
        "UMF_TESTSUITE_ROOT": str(root),
        "PYTHONPATH": os.pathsep.join(filter(None, (str(root), os.environ.get("PYTHONPATH")))),
        "PYTHONIOENCODING": "utf-8",
        "PYTHONDONTWRITEBYTECODE": "1",
    }
    print(f"{target} TestSuite: Total: {len(tests)}", flush=True)
    with tempfile.TemporaryDirectory(prefix="umf-test-run-") as work:
        failed = run_tests(tests, {**environment, "_UMF_TEST_RUN": work})
    print(SEPARATOR)
    return int(failed)


def run_tests(tests, environment):
    failed = False
    for index, (test_id, script) in enumerate(tests):
        start = time.monotonic()
        try:
            reason, stdout, stderr = run_test(script, environment)
        except (OSError, ValueError, RuntimeError) as error:
            reason, stdout, stderr = f"Could not execute {script}: {error}", "", ""
        failed |= bool(reason)
        result = "Failed" if reason else "Passed"
        print(f"[{index}/{len(tests)}] {test_id}: {result} ({time.monotonic() - start:.3f}s)", flush=True)
        if reason:
            print(f"  {reason}")
            for label, contents in (("stdout", stdout), ("stderr", stderr)):
                if contents:
                    print(f"  {label}:\n{contents}")
        elif stdout:
            print(stdout)
    return failed
