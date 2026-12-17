# Copyright (c) 2026 Nelaric Contributors
"""Run repository checks that require the exact source checkout or PR candidate."""

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from common import CONTROL, api, candidate_from_event, json_object, output, require
from editor_plan import editor_plan
from quality import validate_live_pr

SOURCE = Path.cwd()
STYLE = {
    "//": {".h", ".hpp", ".cpp", ".cc", ".cxx", ".inl", ".cs", ".js"},
    "<!--": {".md", ".html", ".xml", ".csproj"},
    "#": {".py", ".sh", ".cmake", ".yml", ".yaml", ".ps1", ".toml"},
    "@rem": {".bat", ".cmd"},
    ";": {".ini"},
}
NAMES = {"CMakeLists.txt", "Doxyfile", ".editorconfig", ".gitattributes", ".gitignore", ".clang-format", ".csharpierrc"}
VENDORED = ("UnrealPlugins/ModFramework/Tools/ThirdParty/",)
PYTHON_ROOTS = {"Scripts", "Setup", "TestSuite"}
GENERATED_DIRECTORIES = {"Binaries", "DerivedDataCache", "Intermediate", "Plugins", "Saved", "__pycache__"}


def git_paths(*args):
    files = subprocess.check_output(["git", "-C", str(SOURCE), *args])
    return [name.decode() for name in files.split(b"\0") if name and not name.decode().startswith(VENDORED)]


def validate_copyright():
    candidate = json.loads(os.environ["CI_IDENTITY"])
    base = candidate["base"] or "HEAD^"
    paths = git_paths("diff", "--name-only", "--diff-filter=ACMRT", "-z", base, "HEAD", "--")
    # Third-party sources retain their upstream attribution at any module depth.
    paths = [relative for relative in paths if "ThirdParty" not in Path(relative).parent.parts]
    failures = []
    for relative in paths:
        path = SOURCE / relative
        marker = next((prefix for prefix, suffixes in STYLE.items() if path.suffix.lower() in suffixes), None)
        if path.name in NAMES or path.name.lower().endswith("dockerfile"):
            marker = "#"
        if not marker:
            continue
        lines = path.read_text(encoding="utf-8-sig").splitlines()
        if lines and (lines[0].startswith("#!") or (marker == "<!--" and lines[0].startswith("<?xml "))):
            lines = lines[1:]
        ending = " -->" if marker == "<!--" else ""
        expected = rf"{re.escape(marker)} Copyright \(c\) [0-9]{{4}} Nelaric Contributors{ending}"
        if not lines or not re.fullmatch(expected, lines[0]):
            failures.append(relative)
    require(not failures, "Missing or misplaced Nelaric copyright notice:\n" + "\n".join(failures))
    print(f"Checked copyright notices on {len(paths)} candidate path(s).")


def validate_configuration():
    files = git_paths("ls-files", "-z")
    checked = 0
    for relative in files:
        path = SOURCE / relative
        if not path.is_file() or path.suffix.lower() not in {".json", ".uproject", ".uplugin"}:
            continue
        try:
            json.loads(path.read_text(encoding="utf-8-sig"))
        except (ValueError, OSError) as error:
            raise ValueError(f"{relative}: {error}") from error
        checked += 1
    print(f"Validated {checked} repository JSON and Unreal configuration files.")


def validate_python():
    checked = 0
    for name in git_paths("ls-files", "--cached", "--others", "--exclude-standard", "-z"):
        relative = Path(name)
        if (
            relative.suffix.lower() != ".py"
            or relative.parts[0] not in PYTHON_ROOTS
            or GENERATED_DIRECTORIES.intersection(relative.parts[1:-1])
        ):
            continue
        path = SOURCE / relative
        if path.is_file():
            compile(path.read_bytes(), relative.as_posix(), "exec")
            checked += 1
    print(f"Validated Python syntax in {checked} source files.")


def supports_editor_jobs() -> bool:
    """Read the SDK issuer's job support from the target commit without executing its code."""
    base = candidate_from_event()["base"]
    if not base:
        return True
    matrix = subprocess.check_output(["git", "show", f"{base}:Scripts/CI/build_matrix.py"], text=True)
    issuer = subprocess.check_output(["git", "show", f"{base}:Scripts/CI/sdk_access.py"], text=True)
    return "EDITOR_JOBS" in issuer and "editor-windows-host" in matrix and "editor-linux-blueprint" in matrix


def plan_tests():
    suite = SOURCE / "TestSuite"
    sys.path.insert(0, str(suite))
    from Source.Infrastructure.Python.TestRunner import editor_catalog

    separate = supports_editor_jobs()
    plan = editor_plan(editor_catalog(suite), separate_jobs=separate)
    output("split-editors", str(separate).lower())
    for job, cases in plan.items():
        print(f"{job}: {len(cases)} Editor cases")
    output("tests", json.dumps(plan, separators=(",", ":")))


def validate_testsuite():
    suite = SOURCE / "TestSuite"
    sys.path.insert(0, str(suite))
    from Source.Infrastructure.Python.TestRunner import SEPARATOR, TEST_MODULES, discover_tests

    modules = (*TEST_MODULES, "Common", "Infrastructure")
    descriptor = json_object(suite / "TestSuite.uproject")
    declared = descriptor["Modules"]
    require(
        len(declared) == len(modules)
        and {item["Name"]: item["Type"] for item in declared} == dict.fromkeys(modules, "Runtime"),
        "TestSuite must declare the nine Runtime modules.",
    )
    targets = ("Editor", "Game")
    for module in modules:
        for name in (f"{module}.Build.cs", f"{module}.cpp"):
            require((suite / "Source" / module / name).is_file(), f"Missing TestSuite module source: {name}")
    for name in ("TestSuite.Target.cs", "TestSuiteEditor.Target.cs"):
        require((suite / "Source" / name).is_file(), f"Missing TestSuite target: {name}")
    for name in ("Source", "Packages"):
        require((suite / "TestMods" / name).is_dir(), f"Missing TestSuite/TestMods/{name}")
    for target in targets:
        discover_tests(suite, target)

    # Verify that a project with no cases succeeds with a zero-case summary.
    with tempfile.TemporaryDirectory(prefix="umf-empty-testsuite-") as directory:
        empty = Path(directory)
        runner = Path("Source/Infrastructure/Python/TestRunner.py")
        (empty / runner.parent).mkdir(parents=True)
        shutil.copyfile(suite / runner, empty / runner)
        for module in TEST_MODULES:
            for classification in ("Common", *targets):
                (empty / "Source" / module / classification / "TestScripts").mkdir(parents=True)
        for target in targets:
            entry = empty / f"Run{target}Test.py"
            shutil.copyfile(suite / entry.name, entry)
            result = subprocess.run([sys.executable, entry], cwd=SOURCE, capture_output=True, text=True, timeout=10)
            expected = (
                f"{SEPARATOR}\n{target} TestSuite: Total: 0\n"
                f"{target} TestSuite: Total: 0, Passed: 0, Errors: 0 (Failed: 0, Not run: 0), Cancelled: 0\n"
                f"{SEPARATOR}\n"
            )
            require(
                result.returncode == 0 and result.stdout == expected and not result.stderr,
                f"{entry.name} failed the empty-suite check:\n{result.stdout}{result.stderr}",
            )
    print("Validated the TestSuite layout and both empty test entry points.")


def validate_naming():
    sys.path.insert(0, str(CONTROL / "Scripts"))
    from check_git_naming import validate

    candidate = json.loads(os.environ["CI_IDENTITY"])
    validate_live_pr(candidate)
    token = os.environ.get("PUBLIC_READ_TOKEN", "")
    path = f"/repos/{candidate['repository']}/pulls/{candidate['pr']}"
    pr = api(path, token)
    subjects = []
    parents = []
    for page in range(1, 4):
        commits = api(f"{path}/commits?per_page=100&page={page}", token)
        subjects.extend(commit["commit"]["message"].splitlines()[0] for commit in commits)
        parents.extend(len(commit["parents"]) for commit in commits)
        if len(commits) < 100:
            break
    require(len(subjects) == pr["commits"], "GitHub did not return every PR commit")
    errors = validate(pr["title"], pr["head"]["ref"], subjects, parent_counts=parents)
    validate_live_pr(candidate)
    require(not errors, "\n".join(errors))
    print(f"Validated PR title, branch name and {len(subjects)} commit subject(s).")


if __name__ == "__main__":
    checks = {
        "copyright": validate_copyright,
        "configuration": validate_configuration,
        "naming": validate_naming,
        "python": validate_python,
        "testsuite": validate_testsuite,
        "plan-tests": plan_tests,
    }
    try:
        checks[sys.argv[1]]()
    except (OSError, ValueError, KeyError, SyntaxError, subprocess.SubprocessError) as error:
        sys.exit(str(error))
