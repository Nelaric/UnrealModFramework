# Copyright (c) 2026 Nelaric Contributors
"""Report documentation and coverage from an existing UBT generation."""

from __future__ import annotations

import json
import re
import subprocess
import sys
import tempfile
from collections import defaultdict
from pathlib import Path

from check_text import ROOT, repository_files
from header_doc_rules import (
    Fields,
    documentation,
    empty_fields,
    is_project_header,
    signature_issues,
    source_comments,
    usable,
)

GUARD = re.compile(r"^\s*(?:(?://[^\n]*|/\*.*?\*/)\s*)*#\s*ifndef\s+(\w+)\s*\n\s*#\s*define\s+\1\b", re.DOTALL)


def normalize(name: str) -> str:
    return "".join(name.split())


def merge_fields(source: Fields, local: Fields) -> Fields:
    named = {tag: entries.copy() for tag, entries in source.named.items()}
    for tag, entries in local.named.items():
        named.setdefault(tag, {}).update(entries)
    return Fields(brief=local.brief or source.brief, named=named, text=source.text | local.text)


def resolve_fields(key: str, by_name: dict[str, set[str]], documents: dict[str, Fields], visiting: set[str]):
    current = documents[key]
    if not current.copy:
        return current
    targets = by_name.get(normalize(current.copy), set())
    if len(targets) != 1:
        return None
    target = next(iter(targets))
    if target in visiting:
        return None
    source = resolve_fields(target, by_name, documents, visiting | {target})
    return merge_fields(source, current) if source is not None else None


def as_ranges(lines: set[int]) -> list[list[int]]:
    result = []
    for line in sorted(lines):
        if result and line == result[-1][1] + 1:
            result[-1][1] = line
        else:
            result.append([line, line])
    return result


def declaration_key(declaration: dict) -> str:
    return declaration["usr"] or f"{declaration['file']}:{declaration['line']}:{declaration['name']}"


def authority(declaration: dict) -> tuple:
    return (
        "/Public/" not in declaration["file"],
        not bool(declaration["comment"]),
        declaration["file"],
        declaration["line"],
    )


def build_report(scan: dict, headers: dict[str, Path]) -> dict:
    if scan.get("format") != "UMF.HeaderDocScan" or scan.get("schemaVersion") != 1:
        raise ValueError("Expected a UMF.HeaderDocScan v1 document")
    covered = {}
    declarations = {}
    units = []
    macros = {}
    for unit in scan["units"]:
        units.append({key: unit[key] for key in ("unit", "status")})
        if unit["status"] != "parsed":
            continue
        for header in unit["headers"]:
            path = "UnrealPlugins/ModRuntime/" + header["file"]
            if path in headers:
                skipped = {line for first, last in header["skipped"] for line in range(first, last + 1)}
                if path not in covered:
                    covered[path] = skipped
                else:
                    # A branch is unseen only when every unit that reaches this header skips it.
                    covered[path].intersection_update(skipped)
        for facts in unit["declarations"]:
            path = "UnrealPlugins/ModRuntime/" + facts["file"]
            if path not in headers:
                continue
            declaration = {**facts, "file": path}
            if facts["macro"]:
                if path not in macros:
                    source = headers[path].read_text(encoding="utf-8-sig")
                    _, comments, _ = source_comments(source)
                    macros[path] = (
                        GUARD.match(source),
                        {doc.line + doc.text.count("\n") + 1: doc.text for doc in comments},
                    )
                guard, comments = macros[path]
                if guard and facts["name"] == guard[1]:
                    continue
                declaration["comment"] = declaration["comment"] or comments.get(facts["line"], "")
            key = declaration_key(declaration)
            if key not in declarations or authority(declaration) < authority(declarations[key]):
                declarations[key] = declaration

    by_name = defaultdict(set)
    documents = {}
    for key, declaration in declarations.items():
        name = declaration["name"]
        scope, _, _ = name.rpartition("::")
        display = declaration["display"]
        by_name[normalize(name)].add(key)
        by_name[normalize(f"{scope}::{display}" if scope else display)].add(key)
        documents[key] = documentation(declaration["comment"])

    diagnostics = []
    unresolved_returns = []
    documented = 0
    for key, declaration in sorted(declarations.items(), key=lambda entry: authority(entry[1])):
        location = {"file": declaration["file"], "line": declaration["line"], "symbol": declaration["name"]}
        unknown_return = not declaration["macro"] and (
            declaration["parameters"] is not None and declaration["returnsValue"] is None
        )
        if unknown_return:
            unresolved_returns.append(location)
        fields = resolve_fields(key, by_name, documents, {key})
        if fields is None:
            issues = ["Resolve @copydoc to a unique documented declaration in the analyzed context"]
        elif not declaration["comment"]:
            issues = ["Add declaration documentation"]
        else:
            issues = signature_issues(
                fields, declaration["parameters"], declaration["templateParameters"], declaration["returnsValue"]
            )
            issues.extend(f"Fill in {tag}" for tag in empty_fields(fields))
            if not usable(fields.brief):
                issues.append("Provide a brief description")
        if not issues and not unknown_return:
            documented += 1
        for message in issues:
            diagnostics.append({**location, "message": message})

    unseen = sorted(headers.keys() - covered.keys())
    skipped = {path: as_ranges(lines) for path, lines in sorted(covered.items()) if lines}
    parsed = sum(unit["status"] == "parsed" for unit in units)
    status = "unavailable"
    if parsed:
        status = "partial" if unseen or skipped or unresolved_returns or parsed != len(units) else "complete"
    return {
        "format": "UMF.HeaderDocumentationReport",
        "schemaVersion": 1,
        "status": status,
        "target": {key: scan[key] for key in ("target", "platform", "architecture", "configuration")},
        "headers": {"total": len(headers), "seen": len(covered), "unseen": unseen, "skippedLines": skipped},
        "declarations": {
            "total": len(declarations),
            "documented": documented,
            "unresolvedReturns": unresolved_returns,
        },
        "translationUnits": units,
        "diagnostics": diagnostics,
    }


def write_report(path: Path, report: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".header-doc-report-", dir=path.parent) as temporary:
        staged = Path(temporary) / "report.json"
        staged.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8", newline="\n")
        staged.replace(path)


def main() -> int:
    if len(sys.argv) != 4:
        print(
            "Usage: python Scripts/report_header_docs.py <generation-request> <plugin-root> <report>",
            file=sys.stderr,
        )
        return 2
    request, plugin, output = (Path(arg).resolve() for arg in sys.argv[1:])
    try:
        if not request.is_file():
            raise ValueError("The target did not publish a UHT generation request")
        # Keep parser failures and timeouts outside the process writing the report.
        result = subprocess.run(
            [sys.executable, Path(__file__).with_name("header_doc_ast.py"), request, plugin],
            capture_output=True,
            encoding="utf-8",
            timeout=180,
            check=True,
        )
        headers = {
            name: path
            for path in repository_files()
            if path.is_file() and is_project_header(name := path.relative_to(ROOT).as_posix())
        }
        report = build_report(json.loads(result.stdout), headers)
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        reason = str(error) if not isinstance(error, subprocess.SubprocessError) else type(error).__name__
        report = {
            "format": "UMF.HeaderDocumentationReport",
            "schemaVersion": 1,
            "status": "unavailable",
            "reason": reason,
        }
    write_report(output, report)
    print(f"Header AST report {report['status']}: {len(report.get('diagnostics', []))} diagnostic(s).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
