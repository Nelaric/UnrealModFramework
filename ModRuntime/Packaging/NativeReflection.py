# Copyright (c) 2026 Nelaric Contributors
"""Generate member descriptors for independent native Mod declarations."""

import hashlib
import re
from bisect import bisect_right
from dataclasses import dataclass, field
from pathlib import Path

IDENTIFIER = re.compile(r"[A-Za-z_][A-Za-z0-9_]*\Z")
INCLUDE = re.compile(r'^\s*#\s*include\s*["<]([^">]+)[">]', re.MULTILINE)
TOKEN = re.compile(
    r"(?P<directive>^[ \t]*#[^\n]*(?<!\\)(?:\\\n[^\n]*)*)"
    r"|(?P<ignore>//[^\n]*|/\*.*?\*/|[^\S\n]+|\n)"
    r'|(?:u8|u|U|L)?R"(?P<delimiter>[^ ()\\\t\r\n]{0,16})\(.*?\)(?P=delimiter)"'
    r"""|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'"""
    r"|[A-Za-z_][A-Za-z0-9_]*|::|\S",
    re.MULTILINE | re.DOTALL,
)
ANNOTATIONS = {"UCLASS", "UPROPERTY", "UFUNCTION", "GENERATED_BODY"}


def include_names(source: str) -> list[str]:
    """Read literal includes outside comments and string literals."""
    return [
        include[1]
        for token in TOKEN.finditer(source)
        if token["directive"] is not None and (include := INCLUDE.match(token[0].replace("\\\n", "")))
    ]


class ReflectionError(ValueError):
    """An invalid or unsupported native reflection declaration."""


@dataclass
class ClassDeclaration:
    """The marked members of one globally scoped native Mod class."""

    name: str
    base: str
    body_line: int
    abstract: bool
    properties: list[tuple[str, str]] = field(default_factory=list)
    functions: list[str] = field(default_factory=list)


class Header:
    """A tokenized C++ source location used for annotation diagnostics."""

    def __init__(self, path: Path, source: str) -> None:
        self.path = path
        line_breaks = [match.start() for match in re.finditer("\n", source)]
        self.tokens = [
            (match[0], bisect_right(line_breaks, match.start()) + 1)
            for match in TOKEN.finditer(source)
            if match["ignore"] is None and match["directive"] is None
        ]

    def value(self, index: int) -> str:
        """Read a token or an end-of-file sentinel."""
        return self.tokens[index][0] if index < len(self.tokens) else ""

    def expect(self, index: int, value: str) -> int:
        """Consume a required token."""
        if self.value(index) != value:
            self.fail(index, f"expected '{value}'")
        return index + 1

    def fail(self, index: int, message: str) -> None:
        """Raise a source-located reflection diagnostic."""
        line = self.tokens[min(index, len(self.tokens) - 1)][1] if self.tokens else 1
        raise ReflectionError(f"{self.path}:{line}: {message}")

    def close(self, index: int, begin: str, end: str) -> int:
        """Return the matching delimiter of a balanced declaration."""
        self.expect(index, begin)
        depth = 1
        for candidate in range(index + 1, len(self.tokens)):
            value = self.value(candidate)
            depth += int(value == begin) - int(value == end)
            if not depth:
                return candidate
        self.fail(index, f"unclosed '{begin}'")

    def specifier(self, index: int, allowed: set[str]) -> tuple[str, int]:
        """Read the optional, single specifier documented by the SDK."""
        end = self.close(index + 1, "(", ")")
        if end == index + 2:
            return "", end + 1
        value = self.value(index + 2)
        if end != index + 3 or value not in allowed:
            self.fail(index, f"unsupported {self.value(index)} specifier")
        return value, end + 1

    def identifier(self, index: int) -> str:
        """Read a required C++ identifier."""
        value = self.value(index)
        if not IDENTIFIER.fullmatch(value):
            self.fail(index, "expected a C++ identifier")
        return value

    def read_class(self, start: int) -> tuple[ClassDeclaration, int]:
        """Read a class declaration and collect its direct annotations."""
        flag, index = self.specifier(start, {"Abstract"})
        index = self.expect(index, "class")
        name = self.identifier(index)
        index += 1
        if self.value(index) == "final":
            index += 1
        index = self.expect(index, ":")
        index = self.expect(index, "public")
        base = self.identifier(index)
        begin = index + 1
        end = self.close(begin, "{", "}")
        index = begin + 1
        body_line = 0
        properties = []
        functions = []
        while index < end:
            value = self.value(index)
            if value == "GENERATED_BODY":
                if body_line:
                    self.fail(index, "duplicate GENERATED_BODY")
                body_line = self.tokens[index][1]
                index = self.expect(self.expect(index + 1, "("), ")")
            elif value == "UPROPERTY":
                annotation, index = self.specifier(index, {"SaveGame", "Transient"})
                name_start = index
                template_depth = 0
                while index < end and self.value(index) not in {";", "=", "{", "(", "["}:
                    token = self.value(index)
                    if token in ANNOTATIONS or (token == "," and not template_depth):
                        self.fail(index, "expected a single instance property declaration")
                    template_depth += int(token == "<") - int(token == ">")
                    index += 1
                if index <= name_start + 1 or self.value(index) not in {";", "=", "{"}:
                    self.fail(name_start, "expected a single instance property with optional initializer")
                properties.append((self.identifier(index - 1), annotation or "None"))
                if self.value(index) == "{":
                    index = self.close(index, "{", "}") + 1
            elif value == "UFUNCTION":
                _, index = self.specifier(index, set())
                while index < end and self.value(index) not in {"(", "{", ";"}:
                    if self.value(index) in ANNOTATIONS:
                        self.fail(index, "expected an instance method declaration")
                    index += 1
                if self.value(index) != "(":
                    self.fail(index, "expected an instance method parameter list")
                functions.append(self.identifier(index - 1))
                index = self.close(index, "(", ")") + 1
            elif value == "{":
                index = self.close(index, "{", "}") + 1
            elif value == "(":
                index = self.close(index, "(", ")") + 1
            elif value == "UCLASS":
                self.fail(index, "nested reflected classes are unsupported")
            else:
                index += 1
        if not body_line:
            self.fail(start, "UCLASS requires GENERATED_BODY")
        if len({name for name, _ in properties}) != len(properties) or len(set(functions)) != len(functions):
            self.fail(start, "duplicate reflected property or overloaded UFUNCTION")
        return ClassDeclaration(name, base, body_line, flag == "Abstract", properties, functions), end + 1

    def declarations(self) -> list[ClassDeclaration]:
        """Return all marked classes and reject stray reflection tokens."""
        classes = []
        index = 0
        depth = 0
        while index < len(self.tokens):
            value = self.value(index)
            if value == "UCLASS":
                if depth:
                    self.fail(index, "reflected classes must be declared at global scope")
                declaration, index = self.read_class(index)
                classes.append(declaration)
            elif value in ANNOTATIONS:
                self.fail(index, f"{value} requires a UCLASS declaration")
            else:
                depth += int(value == "{") - int(value == "}")
                index += 1
        return classes


def class_body(declaration: ClassDeclaration, prefix: str) -> list[str]:
    """Generate checked C++ member-pointer declarations inside the class."""
    name = declaration.name
    build = [
        f"#define {prefix}_{declaration.body_line}_BODY",
        "public:",
        f"using UMFThis = {name};",
        f"using UMFSuper = {declaration.base};",
        f"static constexpr bool UMFAbstract = {'true' if declaration.abstract else 'false'};",
        "static const UClass& StaticClass() {",
        "    static const UClass Type = [] {",
        f'        UClass Data("{name}", &UMFSuper::StaticClass());',
    ]
    for prop, flag in declaration.properties:
        build.append(f'        Data.AddProperty<&UMFThis::{prop}>("{prop}", EPropertyFlags::{flag});')
    for name in declaration.functions:
        build.append(f'        Data.AddFunction<&UMFThis::{name}>("{name}");')
    build.extend(
        [
            "        return Data;",
            "    }();",
            "    return Type;",
            "}",
            "const UClass& GetClass() const override { return StaticClass(); }",
            "private:",
            "template <class> friend struct ::Mod::Native::TChannel;",
        ]
    )
    return build


def generate(source: Path, destination: Path, game_header: Path) -> tuple[Path | None, set[Path]]:
    """Generate headers and the registration translation unit from Native/."""
    paths = []
    classes: dict[str, Path] = {}
    header_names: set[str] = set()
    included_sources: set[Path] = set()
    for path in sorted(source.rglob("*")):
        if not path.is_file() or path.suffix.lower() not in {".cpp", ".h", ".hpp", ".inl"}:
            continue
        text = path.read_text(encoding="utf-8-sig")
        if not any(marker in text for marker in ANNOTATIONS):
            continue
        relative = path.relative_to(source).as_posix()
        if '"' in relative or "\n" in relative:
            raise ReflectionError(f"Invalid reflected header path {relative!r}")
        declarations = Header(path, text).declarations()
        if not declarations:
            continue
        generated = path.stem + ".generated.h"
        includes = include_names(text)
        if not includes or includes[-1] != generated or generated in includes[:-1]:
            raise ReflectionError(f"{path}: include {generated} once after the other headers")
        if generated.casefold() in header_names:
            raise ReflectionError(f"{path}: duplicate reflected header name {generated}")
        header_names.add(generated.casefold())
        for declaration in declarations:
            if declaration.name in classes:
                raise ReflectionError(f"{path}: duplicate reflected class {declaration.name}")
            classes[declaration.name] = path
        prefix = "UMF_" + hashlib.sha256(relative.encode("utf-8")).hexdigest()[:16]
        body = [
            "#pragma once",
            '#include "ModReflection.h"',
            "#undef UMF_CURRENT_FILE",
            f"#define UMF_CURRENT_FILE {prefix}",
        ]
        for declaration in declarations:
            body.append(" \\\n".join(class_body(declaration, prefix)))
        destination.mkdir(parents=True, exist_ok=True)
        (destination / generated).write_text("\n".join(body) + "\n", encoding="utf-8")
        paths.append(relative)
        if path.suffix.lower() == ".cpp":
            included_sources.add(path)
    if not classes:
        return None, included_sources
    if not game_header.is_file():
        raise ReflectionError("This Game SDK does not provide Native SDK reflection.")
    entry = destination / "ModRegistration.cpp"
    code = ['#include "GameNativeSDK.h"', *(f'#include "{path}"' for path in paths)]
    code.extend(
        [
            'extern "C" UMF_EXTENSION_EXPORT uint32_t UMF_EXTENSION_CALL UMF_RegisterExtensionsV2(',
            "    const UMF_ExtensionHostV2* Host, uint64_t Session, UMF_ExtensionSessionV2* Out)",
            "{",
            f"    return Mod::Native::RegisterWorld<{', '.join(classes)}>(Host, Session, Out, &UMF_ConnectGame);",
            "}",
        ]
    )
    entry.write_text("\n".join(code) + "\n", encoding="utf-8")
    return entry, included_sources
