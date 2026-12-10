# Copyright (c) 2026 Nelaric Contributors
"""Shared source and documentation rules for header checks and reports."""

from __future__ import annotations

import re
from dataclasses import dataclass, field
from pathlib import PurePosixPath

from check_doxygen_style import comment_content

HEADER_SUFFIXES = {".h", ".hpp", ".hh", ".hxx"}
EXCLUDED_DIRECTORIES = {"thirdparty", "intermediate", "binaries", "deriveddatacache", "saved", "build"}
SOURCE_TOKEN = re.compile(
    r'(?:u8|[uUL])?R"(?P<raw>[^\s()\\]{0,16})\(.*?\)(?P=raw)"'
    r'|"(?:\\.|[^"\\\n])*"'
    r"|(?<!\w)'(?:\\.|[^'\\\n])*'"
    r"|(?P<comment>//(?:\\\n|[^\n])*|/\*.*?(?:\*/|\Z))",
    re.DOTALL,
)
TAG = re.compile(r"@(?P<name>[A-Za-z][A-Za-z0-9_]*)(?:\[\s*(?:in|out|in\s*,\s*out)\s*\])?(?:\s+|$)")
NAME = re.compile(r"[A-Za-z_][A-Za-z_0-9]*\Z")
PLACEHOLDER = re.compile(r"(?:TODO|TBD|WIP|N/A|\.{3}|<description>|description)\.?", re.IGNORECASE)
NAMED_FIELDS = {"param", "tparam", "retval", "throws", "exception"}
TEXT_FIELDS = {"brief", "return", "pre", "post", "note", "warning", "deprecated", "since"}


def is_project_header(path: str) -> bool:
    name = PurePosixPath(path)
    return (
        not name.is_absolute()
        and ".." not in name.parts
        and name.suffix.lower() in HEADER_SUFFIXES
        and not name.name.lower().endswith((".generated.h", ".gen.h"))
        and EXCLUDED_DIRECTORIES.isdisjoint(part.lower() for part in name.parts[:-1])
    )


def is_documentation(comment: str) -> bool:
    return comment.startswith(("///", "//!", "/**", "/*!"))


def usable(text: str) -> bool:
    normalized = " ".join(text.split())
    return bool(normalized and not PLACEHOLDER.fullmatch(normalized))


@dataclass(frozen=True)
class Comment:
    line: int
    text: str


def source_comments(source: str) -> tuple[str, list[Comment], Comment | None]:
    """Returns source for the style checker, Doxygen comments and the file comment."""
    docs = []
    file_docs = None
    masked = []
    end = 0
    before_code = True
    line = 1
    for token in SOURCE_TOKEN.finditer(source):
        between = source[end : token.start()]
        masked.append(between)
        line += between.count("\n")
        before_code &= not between.strip()
        content = token.group()
        if token.group("comment") and is_documentation(content):
            doc = Comment(line, content)
            docs.append(doc)
            if before_code and file_docs is None:
                file_docs = doc
            masked.append(content)
        else:
            before_code &= token.group("comment") is not None
            masked.append(re.sub(r"[^\n\t]", " ", content))
        line += content.count("\n")
        end = token.end()
    masked.append(source[end:])
    return "".join(masked), docs, file_docs


@dataclass
class Fields:
    brief: str = ""
    named: dict[str, dict[str, str]] = field(default_factory=dict)
    text: dict[str, str] = field(default_factory=dict)
    copy: str = ""
    file: bool = False


def documentation(raw: str) -> Fields:
    """Reads the tags needed by the checks, preserving multi-line field text."""
    result = Fields()
    text = raw.strip()
    if text.startswith(("///", "//!")):
        lines = [re.sub(r"^\s*//[/!](?:<)?\s?", "", line) for line in text.splitlines()]
    elif text.startswith(("/**", "/*!")):
        lines = [
            comment_content(line, first=index == 0)
            for index, line in enumerate(text[3:].removesuffix("*/").splitlines())
        ]
    else:
        return result

    sections: list[tuple[str, list[str]]] = [("", [])]
    in_example = False
    for line in lines:
        value = line.strip()
        if value.startswith(("```", "~~~")):
            in_example = not in_example
            continue
        if in_example:
            continue
        if match := TAG.match(value):
            sections.append((match["name"], [value[match.end() :]]))
        elif value:
            sections[-1][1].append(value)
    for name, parts in sections:
        value = " ".join(part for part in parts if part)
        if name == "brief" or (not name and value):
            result.brief = value
            if name:
                result.text[name] = value
        elif name in NAMED_FIELDS:
            parts = value.split(maxsplit=1)
            target = parts[0] if parts else ""
            description = parts[1] if len(parts) == 2 else ""
            targets = target.split(",") if name in {"param", "tparam"} else [target]
            for parameter in targets:
                result.named.setdefault(name, {})[parameter] = description.strip()
        elif name == "copydoc":
            result.copy = parts[0].strip()
            if not result.copy:
                result.text["copydoc"] = ""
        elif name == "file":
            result.file = True
        elif name in TEXT_FIELDS:
            result.text[name] = value
    return result


def empty_fields(fields: Fields) -> list[str]:
    missing = [f"@{tag}" for tag, value in fields.text.items() if not usable(value)]
    for tag, entries in fields.named.items():
        missing.extend(f"@{tag} {name}".rstrip() for name, value in entries.items() if not name or not usable(value))
    return missing


def signature_issues(
    fields: Fields, parameters: list[str] | None, template_parameters: list[str] | None, returns_value: bool | None
) -> list[str]:
    issues = []
    for tag, names in (("param", parameters), ("tparam", template_parameters)):
        if names is None:
            continue
        entries = fields.named.get(tag, {})
        issues.extend(f"Missing @{tag} {name}" for name in names if name not in entries)
        issues.extend(f"@{tag} {name} is absent from the declaration" for name in entries if name not in names)
    if returns_value and "return" not in fields.text and not fields.named.get("retval"):
        issues.append("Missing @return or @retval")
    return issues
