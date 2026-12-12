# Copyright (c) 2026 Nelaric Contributors
"""Verify ModTool's command-line contract with the built executable."""

import argparse
import hashlib
import json
import re
import struct
import subprocess
import tempfile
from pathlib import Path

from CI.development import require, write_json
from CI.native_cases import run_cases


def invoke(tool, *arguments, status=0):
    result = subprocess.run([tool, *arguments], capture_output=True, encoding="utf-8", timeout=30)
    require(
        result.returncode == status,
        f"{arguments!r} returned {result.returncode}, expected {status}.\n{result.stdout}{result.stderr}",
    )
    return result


def check_syntax(tool):
    cases = [
        (("other",), "unknown command group 'other'", ""),
        (("header", "other"), "unknown command 'other'", "header"),
        (("--other",), "unknown global option '--other'", ""),
        (("header", "generate", "--other", "file"), "unknown option '--other'", "header generate"),
        (
            ("header", "generate", "--request", "one.json", "--request", "two.json"),
            "duplicate option --request",
            "header generate",
        ),
        (("header", "generate"), "missing required option --request", "header generate"),
        (("header", "generate", "--request"), "missing value for --request", "header generate"),
        (("header", "generate", "--request", ""), "missing value for --request", "header generate"),
        (("header", "generate", "--request", "--help"), "missing value for --request", "header generate"),
        (("header", "generate", "request.json"), "unexpected positional argument", "header generate"),
        (
            ("source", "analyze-hooks", "--request", "unread.json", "--hook-mode", "preview"),
            "Supported values: rewrite validate",
            "source analyze-hooks",
        ),
        (
            ("build", "validate-metadata", "--source-commit", "abcd"),
            "40-character lowercase hexadecimal commit ID",
            "build validate-metadata",
        ),
        (("sdk", "--version"), "only available at application scope", "sdk"),
        (("--version", "extra"), "must be used by itself", ""),
        (
            ("header", "generate", "--request", "request.json", "--help"),
            "cannot be combined with command options",
            "header generate",
        ),
    ]
    for arguments, reason, scope in cases:
        result = invoke(tool, *arguments, status=64)
        command = " ".join(filter(None, ("ModTool", scope)))
        require(
            not result.stdout
            and result.stderr.startswith(f"{command}: syntax error:")
            and reason in result.stderr
            and f"Run '{command} --help' for usage." in result.stderr,
            f"Incorrect syntax diagnostic for {arguments!r}: {result.stderr}",
        )


def check_help_and_version(tool):
    app = invoke(tool, "--help")
    require(not app.stderr and app.stdout == invoke(tool).stdout, "Expected application help on stdout")
    commands = {
        "header": "generate",
        "source": "analyze-hooks",
        "build": "inspect-binary",
        "sdk": "inspect-bundle",
    }
    for group, command in commands.items():
        require(f"  {group}  " in app.stdout, f"Missing application help for {group}")
        help_result = invoke(tool, group, "--help")
        require(
            not help_result.stderr and f"  {command}  " in help_result.stdout,
            f"Missing group help for {command}: {help_result.stdout}",
        )
    build = invoke(tool, "build", "--help")
    require("stage-host-sources" not in build.stdout, "Group help must omit internal integration commands")
    internal = invoke(tool, "build", "stage-host-sources", "--help")
    require("Internal integration command." in internal.stdout, "Internal commands must have scoped help")
    command = invoke(tool, "source", "analyze-hooks", "--help")
    require(
        not command.stderr
        and "Usage: ModTool source analyze-hooks --request" in command.stdout
        and "--request <path> (path, required)" in command.stdout
        and "--hook-mode <rewrite|validate> (enum, optional, default rewrite)" in command.stdout,
        f"Command help must display the parameter contract: {command.stdout}",
    )
    version = invoke(tool, "--version")
    require(
        not version.stderr and re.fullmatch(r"ModTool \d+\.\d+\.\d+\n", version.stdout),
        f"Unexpected version output: {version.stdout!r}",
    )


def check_paths_and_business_status(tool, root):
    source = root / "source \u6587\u4ef6.dll"
    contents = b"ModTool CLI fixture"
    source.write_bytes(contents)
    result = invoke(tool, "build", "hash-file", "--file", source)
    require(
        not result.stderr and result.stdout == hashlib.sha256(contents).hexdigest() + "\n",
        "Hash output must contain the digest of the supplied path",
    )
    missing = invoke(tool, "build", "hash-file", "--file", root / "missing.dll", status=1)
    require(
        not missing.stdout and "missing.dll" in missing.stderr and "syntax error:" not in missing.stderr,
        f"A missing input is a business error: {missing.stderr}",
    )
    project = root / "Fixture.uproject"
    write_json(project, {"FileVersion": 3})
    stale = invoke(
        tool,
        "header",
        "check-metadata-options",
        "--metadata-options",
        root / "missing.json",
        "--project",
        project,
        status=2,
    )
    require(not stale.stdout and "Metadata option catalog not found" in stale.stderr, "Expected status 2 for refresh")


def check_default_mode(tool, root):
    request = root / "HookSourceRequest.json"
    write_json(request, {})
    command = ("source", "analyze-hooks", "--request", request)
    implicit = invoke(tool, *command, status=1)
    explicit = invoke(tool, *command, "--hook-mode", "rewrite", status=1)
    require(
        not implicit.stdout and implicit.stderr == explicit.stderr and "UMF.HookSourceRequest" in implicit.stderr,
        f"The default mode did not reach request validation: {implicit.stderr}",
    )


def archive_member(name, data):
    # An ar header ends with a backtick and newline. Odd payloads are padded to an even offset.
    header = f"{name:<16}{0:<12}{0:<6}{0:<6}{'644':<8}{len(data):<10}`\n".encode("ascii")
    return header + data + (b"\n" if len(data) % 2 else b"")


def check_repeatable_symbols(tool, root):
    archive = root / "fixture.lib"
    names = ["fixture_first", "fixture_second"]
    strings = b"".join(name.encode("ascii") + b"\0" for name in names)
    index_size = 3 * 4 + len(strings)
    object_offset = 8 + 60 + index_size + index_size % 2
    index = struct.pack(">III", len(names), object_offset, object_offset) + strings
    # The x64 COFF header and archive index are enough for the native inspector.
    object_header = struct.pack("<HHIIIHH", 0x8664, 0, 0, 0, 0, 0, 0)
    archive.write_bytes(b"!<arch>\n" + archive_member("/", index) + archive_member("fixture.obj/", object_header))
    result = invoke(
        tool,
        "build",
        "inspect-archive",
        "--anchor",
        names[0],
        "--architecture",
        "x64",
        "--file",
        archive,
        "--platform",
        "Win64",
        "--anchor",
        names[1],
    )
    report = json.loads(result.stdout)
    require(
        not result.stderr and report["format"] == "UMF.ArchiveInspection" and report["requiredSymbols"] == names,
        "Repeated symbols must reach the inspector in argument order",
    )
    absent = invoke(
        tool,
        "build",
        "inspect-archive",
        "--file",
        archive,
        "--platform",
        "Win64",
        "--architecture",
        "x64",
        status=64,
    )
    require(not absent.stdout and "missing required option --anchor" in absent.stderr, "Expected a required symbol")


def check_sdk_output(tool, root):
    bundle = root / "SDK bundle"
    output = root / "inspection.json"
    manifest = bundle / "Manifest.json"
    write_json(
        manifest,
        {
            "format": "UMF.ModSdkBundle",
            "schemaVersion": 0,
            "sdkVersion": "1.0.0",
            "inputFingerprint": "a" * 64,
            "capabilities": {"probe": True},
        },
    )
    result = invoke(tool, "sdk", "inspect-bundle", "--bundle", bundle)
    report = json.loads(result.stdout)
    require(
        not result.stderr and report["format"] == "UMF.SdkInspection" and report["capabilities"] == {"probe": True},
        "The default SDK output must be a complete JSON document",
    )
    explicit = invoke(tool, "sdk", "inspect-bundle", "--output", output, "--bundle", bundle)
    require(
        not explicit.stdout and not explicit.stderr and json.loads(output.read_text(encoding="utf-8")) == report,
        "The optional destination must receive the same SDK inspection report",
    )
    write_json(manifest, {})
    failure = invoke(tool, "sdk", "inspect-bundle", "--bundle", bundle, "--output", output, status=1)
    error = json.loads(output.read_text(encoding="utf-8"))
    require(
        not failure.stdout
        and error["format"] == "UMF.SdkResult"
        and error["status"] == "Failed"
        and error["message"] in failure.stderr,
        "SDK failures must keep the diagnostic and structured output intact",
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("modtool", type=Path)
    tool = parser.parse_args().modtool.resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="modtool-cli-") as directory:
        root = Path(directory)
        run_cases(
            [
                ("Syntax errors", check_syntax, tool),
                ("Scoped help and version", check_help_and_version, tool),
                ("Paths and business exit status", check_paths_and_business_status, tool, root),
                ("Default enum mode", check_default_mode, tool, root),
                ("Required and repeatable symbols", check_repeatable_symbols, tool, root),
                ("SDK output and optional destination", check_sdk_output, tool, root),
            ]
        )


if __name__ == "__main__":
    main()
