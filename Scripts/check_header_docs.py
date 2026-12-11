# Copyright (c) 2026 Nelaric Contributors
"""Check new and changed header documentation against a Git baseline."""

from __future__ import annotations

import re
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from bisect import bisect_right
from dataclasses import dataclass
from difflib import SequenceMatcher
from pathlib import Path

from check_doxygen_style import check_source
from check_text import ROOT
from header_doc_rules import (
    NAME,
    Fields,
    documentation,
    empty_fields,
    is_project_header,
    signature_issues,
    source_comments,
    usable,
)

BUILTIN_VALUE = re.compile(
    r"(?:const |volatile |signed |unsigned |short |long )*"
    r"(?:bool|char|char8_t|char16_t|char32_t|wchar_t|short|int|long|float|double|signed|unsigned)"
)
TEMPLATE_NAME = re.compile(r"(?:class|typename)\s*(?:\.\.\.\s*)?([A-Za-z_]\w*)")


@dataclass(frozen=True)
class Finding:
    path: str
    line: int
    rule: str
    message: str
    context: str = ""

    def __str__(self) -> str:
        return f"{self.path}:{self.line}: {self.rule}: {self.message}"


@dataclass(frozen=True)
class Header:
    path: str
    previous: str | None
    before: str
    after: str


def git(*args: str) -> bytes:
    return subprocess.check_output(["git", *args], cwd=ROOT)


def changed_headers(base: str) -> list[Header]:
    revision = git("rev-parse", "--verify", "--end-of-options", f"{base}^{{commit}}").decode().strip()
    changes = git("diff", "--name-status", "--find-renames", "-z", revision, "--").decode().split("\0")
    headers = []
    entries = iter(changes[:-1])
    for status in entries:
        previous = next(entries)
        path = next(entries) if status.startswith(("R", "C")) else previous
        if status.startswith("D") or not is_project_header(path):
            continue
        source = ROOT / path
        if source.is_symlink() or not source.is_file():
            continue
        prior = previous if not status.startswith(("A", "C")) and is_project_header(previous) else None
        before = git("show", f"{revision}:{prior}").decode("utf-8-sig") if prior else ""
        headers.append(Header(path, prior, before.replace("\r\n", "\n"), source.read_text(encoding="utf-8-sig")))
    return headers


def source_findings(path: str, source: str) -> tuple[str, list[Finding], list[Finding]]:
    masked, comments, file_comment = source_comments(source)
    fields = documentation(file_comment.text) if file_comment else Fields()
    line = file_comment.line if file_comment else 1
    header_issues = []
    if not fields.file:
        header_issues.append(
            Finding(path, line, "DOC_FILE", "Add an @file comment before the first directive or declaration")
        )
    if not usable(fields.text.get("brief", "")):
        header_issues.append(Finding(path, line, "DOC_FILE_BRIEF", "Add a nonempty @brief to the file comment"))
    issues = []
    for result in check_source(masked, path):
        number, _, message = result.removeprefix(path + ":").partition(": ")
        issues.append(Finding(path, int(number), "DOC_FORMAT", message))
    for comment in comments:
        for missing in empty_fields(documentation(comment.text)):
            issues.append(Finding(path, comment.line, "DOC_FIELD", f"Fill in {missing}", comment.text))
    return file_comment.text if file_comment else "", header_issues, issues


def changed_source_findings(header: Header) -> list[Finding]:
    before_file, prior_file, prior_style = source_findings(header.path, header.before)
    after_file, current_file, current_style = source_findings(header.path, header.after)
    same_file_comment = header.previous is not None and before_file == after_file
    prior_file_keys = {(item.rule, item.message) for item in prior_file} if same_file_comment else set()
    findings = [item for item in current_file if (item.rule, item.message) not in prior_file_keys]
    unchanged = {}
    # Map legacy findings across line moves so unrelated edits do not reopen them.
    before = header.before.splitlines()
    after = header.after.splitlines()
    for old, new, size in SequenceMatcher(None, before, after, autojunk=False).get_matching_blocks():
        unchanged.update((new + index + 1, old + index + 1) for index in range(size))
    prior_style_keys = {(item.line, item.rule, item.message, item.context) for item in prior_style}
    findings.extend(
        item
        for item in current_style
        if (unchanged.get(item.line), item.rule, item.message, item.context) not in prior_style_keys
    )
    return findings


def node_text(node: ET.Element | None) -> str:
    return " ".join("".join(node.itertext()).split()) if node is not None else ""


def xml_fields(declaration: ET.Element) -> Fields:
    fields = Fields(brief=node_text(declaration.find("briefdescription")))
    for section in ("briefdescription", "detaileddescription"):
        for kind, tag in (("param", "param"), ("templateparam", "tparam"), ("retval", "retval")):
            for item in declaration.findall(f"./{section}//parameterlist[@kind='{kind}']/parameteritem"):
                description = node_text(item.find("parameterdescription"))
                for name in item.findall("./parameternamelist/parametername"):
                    fields.named.setdefault(tag, {})[node_text(name)] = description
        if value := node_text(declaration.find(f"./{section}//simplesect[@kind='return']")):
            fields.text.setdefault("return", value)
    return fields


def xml_template_names(declaration: ET.Element) -> list[str] | None:
    names = []
    for parameter in declaration.findall("./templateparamlist/param"):
        name = parameter.findtext("declname") or parameter.findtext("defname")
        if name is None:
            match = TEMPLATE_NAME.fullmatch(node_text(parameter.find("type")))
            if not match:
                return None
            name = match[1]
        if not NAME.fullmatch(name):
            return None
        names.append(name)
    return names


def xml_known_return(declaration: ET.Element) -> bool:
    result = declaration.find("type")
    spelling = node_text(result)
    return bool(
        BUILTIN_VALUE.fullmatch(spelling)
        or spelling.endswith(("*", "&"))
        or (result is not None and result.find("./ref[@kindref='compound']") is not None and spelling)
    )


def xml_findings(
    xml_root: Path, sources: dict[str, str]
) -> dict[tuple[str, str, str, str], tuple[tuple, list[Finding]]]:
    locations = {}
    for path, source in sources.items():
        _, comments, _ = source_comments(source)
        positions = [item.line for item in comments]
        locations[path] = (source.splitlines(), comments, positions)
    outcomes = {}
    for xml in sorted(xml_root.glob("*.xml")):
        tree = ET.parse(xml).getroot()
        for declaration in tree.findall(".//memberdef[@kind='function']") + tree.findall("./compounddef"):
            if declaration.tag == "compounddef" and declaration.find("templateparamlist") is None:
                continue
            location = declaration.find("location")
            if location is None:
                continue
            path = (location.get("declfile") or location.get("file", "")).replace("\\", "/").removeprefix("./")
            if path not in sources:
                continue
            line = int(location.get("declline") or location.get("line", "0"))
            lines, comments, positions = locations[path]
            previous = bisect_right(positions, line) - 1
            if previous >= 0:
                comment = comments[previous]
                end = comment.line + comment.text.count("\n")
                gap = "\n".join(lines[end:line])
                if documentation(comment.text).copy and end <= line and not any(token in gap for token in ";}"):
                    continue
            brief = node_text(declaration.find("briefdescription"))
            details = node_text(declaration.find("detaileddescription"))
            if not (brief or details):  # Undocumented declarations are measured by the report.
                continue
            name = (
                declaration.findtext("qualifiedname")
                or declaration.findtext("compoundname")
                or declaration.findtext("name", "")
            )
            signature = declaration.findtext("argsstring", "")
            parameters = [
                parameter for param in declaration.findall("./param") if (parameter := param.findtext("declname"))
            ]
            template_parameters = xml_template_names(declaration)
            fields = xml_fields(declaration)
            messages = signature_issues(fields, parameters, template_parameters, xml_known_return(declaration))
            if not usable(fields.brief):
                messages.append("Provide a brief description")
            key = (path, declaration.attrib["kind"], name, signature)
            fingerprint = (node_text(declaration.find("type")), parameters, template_parameters, brief, details)
            outcomes[key] = (
                fingerprint,
                [Finding(path, line, "DOC_SIGNATURE", f"{name}{signature}: {message}") for message in messages],
            )
    return outcomes


def doxygen_findings(sources: dict[str, str]) -> dict:
    if not sources:
        return {}
    with tempfile.TemporaryDirectory(prefix="umf-header-docs-") as directory:
        root = Path(directory)
        inputs = root / "headers"
        for name, source in sources.items():
            path = inputs / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(source, encoding="utf-8", newline="\n")
        settings = (ROOT / "Doxyfile").read_text(encoding="utf-8")
        settings += """
INPUT = .
USE_MDFILE_AS_MAINPAGE =
OUTPUT_DIRECTORY = ../out
FILE_PATTERNS = *.h *.hpp *.hh *.hxx
# Parse ABI function pointers without the platform calling-convention token.
PREDEFINED += UMF_EXTENSION_CALL:=
STRIP_FROM_PATH = .
EXTRACT_ALL = YES
EXTRACT_PRIVATE = YES
EXTRACT_STATIC = YES
GENERATE_HTML = NO
GENERATE_XML = YES
WARN_AS_ERROR = NO
"""
        result = subprocess.run(
            ["doxygen", "-"], input=settings, text=True, encoding="utf-8", cwd=inputs, capture_output=True, timeout=120
        )
        xml = root / "out/xml"
        if result.returncode or not (xml / "index.xml").is_file():
            raise ValueError(f"Doxygen did not produce a header index. {result.stderr.strip()}")
        return xml_findings(xml, sources)


def check_headers(headers: list[Header]) -> list[Finding]:
    issues = [issue for header in headers for issue in changed_source_findings(header)]
    before = doxygen_findings({header.path: header.before for header in headers if header.previous is not None})
    after = doxygen_findings({header.path: header.after for header in headers})
    for key, (fingerprint, findings) in after.items():
        if findings and (key not in before or before[key][0] != fingerprint):
            issues.extend(findings)
    return sorted(set(issues), key=lambda item: (item.path, item.line, item.rule, item.message))


def main() -> int:
    if len(sys.argv) != 2:
        print("Usage: python Scripts/check_header_docs.py <base-commit>", file=sys.stderr)
        return 2
    try:
        headers = changed_headers(sys.argv[1])
        issues = check_headers(headers)
    except (OSError, ValueError, subprocess.SubprocessError, ET.ParseError) as error:
        print(f"Header documentation check could not complete: {error}", file=sys.stderr)
        return 2
    for issue in issues:
        print(issue, file=sys.stderr)
    print(f"Checked {len(headers)} changed headers; {len(issues)} documentation issue(s).")
    return int(bool(issues))


if __name__ == "__main__":
    raise SystemExit(main())
