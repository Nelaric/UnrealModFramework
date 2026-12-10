# Copyright (c) 2026 Nelaric Contributors
"""Read header declarations and preprocessing coverage using UBT inputs."""

from __future__ import annotations

import ctypes as c
import json
import os
import sys
from enum import IntEnum
from pathlib import Path

from header_doc_rules import HEADER_SUFFIXES


class CursorKind(IntEnum):
    """Declaration kinds from clang-c/Index.h."""

    STRUCT = 2
    UNION = 3
    CLASS = 4
    ENUM = 5
    FIELD = 6
    ENUM_CONSTANT = 7
    FUNCTION = 8
    VARIABLE = 9
    PARAMETER = 10
    TYPEDEF = 20
    METHOD = 21
    NAMESPACE = 22
    CONSTRUCTOR = 24
    DESTRUCTOR = 25
    CONVERSION = 26
    TEMPLATE_TYPE_PARAMETER = 27
    TEMPLATE_VALUE_PARAMETER = 28
    TEMPLATE_TEMPLATE_PARAMETER = 29
    FUNCTION_TEMPLATE = 30
    CLASS_TEMPLATE = 31
    CLASS_TEMPLATE_SPECIALIZATION = 32
    TYPE_ALIAS = 36
    INVALID = 70
    TRANSLATION_UNIT = 350
    MACRO = 501
    TYPE_ALIAS_TEMPLATE = 601
    CONCEPT = 604


DEFINITIONS = {
    CursorKind.STRUCT,
    CursorKind.UNION,
    CursorKind.CLASS,
    CursorKind.ENUM,
    CursorKind.CLASS_TEMPLATE,
    CursorKind.CLASS_TEMPLATE_SPECIALIZATION,
}
CALLABLES = {
    CursorKind.FUNCTION,
    CursorKind.METHOD,
    CursorKind.CONSTRUCTOR,
    CursorKind.DESTRUCTOR,
    CursorKind.CONVERSION,
    CursorKind.FUNCTION_TEMPLATE,
}
OTHER_DECLARATIONS = {
    CursorKind.FIELD,
    CursorKind.ENUM_CONSTANT,
    CursorKind.VARIABLE,
    CursorKind.TYPEDEF,
    CursorKind.NAMESPACE,
    CursorKind.TYPE_ALIAS,
    CursorKind.MACRO,
    CursorKind.TYPE_ALIAS_TEMPLATE,
    CursorKind.CONCEPT,
}
TEMPLATE_PARAMETERS = {
    CursorKind.TEMPLATE_TYPE_PARAMETER,
    CursorKind.TEMPLATE_VALUE_PARAMETER,
    CursorKind.TEMPLATE_TEMPLATE_PARAMETER,
}

BREAK, CONTINUE, RECURSE = range(3)
DETAILED_PREPROCESSING_RECORD = 0x01
SKIP_FUNCTION_BODIES = 0x40
DIAGNOSTIC_ERROR = 3
VOID_TYPE = 2
UNRESOLVED_TYPES = {0, 1, 26, 118}  # Invalid, unexposed, dependent and auto types.
COMMENT_TOKEN = 4


class Cursor(c.Structure):
    _fields_ = [("kind", c.c_int), ("extra", c.c_int), ("data", c.c_void_p * 3)]


class ClangType(c.Structure):
    _fields_ = [("kind", c.c_int), ("data", c.c_void_p * 2)]


class ClangString(c.Structure):
    _fields_ = [("data", c.c_void_p), ("flags", c.c_uint)]


class Location(c.Structure):
    _fields_ = [("data", c.c_void_p * 2), ("offset", c.c_uint)]


class SourceRange(c.Structure):
    _fields_ = [("data", c.c_void_p * 2), ("begin", c.c_uint), ("end", c.c_uint)]


class RangeList(c.Structure):
    _fields_ = [("count", c.c_uint), ("ranges", c.POINTER(SourceRange))]


class Token(c.Structure):
    _fields_ = [("data", c.c_uint * 4), ("pointer", c.c_void_p)]


CursorVisitor = c.CFUNCTYPE(c.c_int, Cursor, Cursor, c.c_void_p)
InclusionVisitor = c.CFUNCTYPE(None, c.c_void_p, c.POINTER(Location), c.c_uint, c.c_void_p)
Handle = c.c_void_p
UIntPointer = c.POINTER(c.c_uint)
LocationArguments = (Location, c.POINTER(Handle), UIntPointer, UIntPointer, UIntPointer)

CLANG_FUNCTIONS = {
    "createIndex": (Handle, c.c_int, c.c_int),
    "disposeIndex": (None, Handle),
    "parseTranslationUnit2FullArgv": (
        c.c_int,
        Handle,
        c.c_char_p,
        c.POINTER(c.c_char_p),
        c.c_int,
        Handle,
        c.c_uint,
        c.c_uint,
        c.POINTER(Handle),
    ),
    "disposeTranslationUnit": (None, Handle),
    "getNumDiagnostics": (c.c_uint, Handle),
    "getDiagnostic": (Handle, Handle, c.c_uint),
    "getDiagnosticSeverity": (c.c_int, Handle),
    "disposeDiagnostic": (None, Handle),
    "getTranslationUnitCursor": (Cursor, Handle),
    "visitChildren": (c.c_uint, Cursor, CursorVisitor, Handle),
    "getInclusions": (None, Handle, InclusionVisitor, Handle),
    "getExpansionLocation": (None, *LocationArguments),
    "getSpellingLocation": (None, *LocationArguments),
    "getRangeStart": (Location, SourceRange),
    "getRangeEnd": (Location, SourceRange),
    "getSkippedRanges": (c.POINTER(RangeList), Handle, Handle),
    "disposeSourceRangeList": (None, c.POINTER(RangeList)),
    "getCString": (c.c_char_p, ClangString),
    "disposeString": (None, ClangString),
    "getFileName": (ClangString, Handle),
    "File_tryGetRealPathName": (ClangString, Handle),
    "getCursorLocation": (Location, Cursor),
    "getCursorExtent": (SourceRange, Cursor),
    "getCursorSpelling": (ClangString, Cursor),
    "getCursorDisplayName": (ClangString, Cursor),
    "getCursorUSR": (ClangString, Cursor),
    "getCursorSemanticParent": (Cursor, Cursor),
    "isCursorDefinition": (c.c_uint, Cursor),
    "getCursorResultType": (ClangType, Cursor),
    "getCanonicalType": (ClangType, ClangType),
    "Cursor_getCommentRange": (SourceRange, Cursor),
    "Cursor_getRawCommentText": (ClangString, Cursor),
    "Cursor_isMacroFunctionLike": (c.c_uint, Cursor),
    "tokenize": (None, Handle, SourceRange, c.POINTER(c.POINTER(Token)), UIntPointer),
    "getTokenSpelling": (ClangString, Handle, Token),
    "getTokenKind": (c.c_int, Token),
    "disposeTokens": (None, Handle, c.POINTER(Token), c.c_uint),
}


def split_arguments(text: str) -> list[str]:
    """Split UBT command or response text, preserving Windows path separators."""
    arguments = []
    token = []
    quote = ""
    started = False
    characters = iter(range(len(text)))
    for index in characters:
        character = text[index]
        if character.isspace() and not quote:
            if started:
                arguments.append("".join(token))
                token.clear()
                started = False
            continue
        started = True
        if character == "\\" and text[index + 1 : index + 2] == '"':
            token.append('"')
            next(characters)
        elif character in {"'", '"'} and character == quote:
            quote = ""
        elif character in {"'", '"'} and not quote:
            quote = character
        else:
            token.append(character)
    if quote:
        raise ValueError("Unclosed quote in a UBT compiler command")
    if started:
        arguments.append("".join(token))
    return arguments


def expand_responses(arguments: list[str], directory: Path, active: frozenset[Path] = frozenset()):
    for argument in arguments:
        if not argument.startswith("@"):
            yield argument
            continue
        response = (directory / argument[1:]).resolve(strict=True)
        if response in active:
            raise ValueError("Recursive compiler response file")
        yield from expand_responses(
            split_arguments(response.read_text(encoding="utf-8-sig")), directory, active | {response}
        )


def msvc_arguments(arguments: list[str]):
    prefixes = {"/external:I": "-isystem", "/FI": "-include", "/I": "-I", "/D": "-D", "/U": "-U"}
    flags = {
        "/J": "-funsigned-char",
        "/GR-": "-fno-rtti",
        "/GR": "-frtti",
        "/fp:fast": "-ffast-math",
    }
    tokens = iter(arguments)
    for argument in tokens:
        for prefix, replacement in prefixes.items():
            if argument.startswith(prefix):
                value = argument[len(prefix) :] or next(tokens, "")
                if not value:
                    raise ValueError(f"Missing value after {prefix}")
                yield replacement
                yield value
                break
        else:
            if argument in flags:
                yield flags[argument]
            elif argument.startswith("/std:"):
                yield "-std=" + argument[5:]
            elif argument.startswith("/EH"):
                yield "-fexceptions"
            elif argument.startswith("/Zp"):
                yield "-fpack-struct=" + argument[3:]


def clang_arguments(arguments: list[str], directory: Path, source: Path):
    tokens = iter(arguments)
    for argument in tokens:
        if argument in {"-o", "-MF", "-MT", "-MQ", "-MJ"}:
            next(tokens, None)
        elif argument in {"-c", "-fsyntax-only", "-gz", "-MD", "-MMD", "-MP"} or argument.startswith(
            ("-gz=", "-MF", "-MT", "-MQ", "-MJ")
        ):
            continue
        elif Path(os.path.abspath(directory / argument)) != source:
            yield argument


def prepare_command(entry: dict, analysis: list[str]) -> tuple[Path, Path, list[str]]:
    directory = Path(entry["directory"]).absolute()
    source = Path(os.path.abspath(directory / entry["file"]))
    raw = entry["arguments"] if "arguments" in entry else split_arguments(entry["command"])
    if not isinstance(raw, list) or not all(isinstance(argument, str) for argument in raw):
        raise ValueError("Expected a list of compiler arguments")
    command = list(expand_responses(raw, directory))
    if not command:
        raise ValueError("Empty UBT compiler command")
    # A normal UBT build can replace the saved response files with PCH inputs.
    if any(argument.startswith("/Yu") or argument == "-include-pch" for argument in command):
        raise ValueError("Header observation requires the UBT compilation database generated with NoPCH")
    msvc = Path(command[0]).name.casefold() in {"cl.exe", "clang-cl.exe"}
    arguments = ["clang" if msvc else command[0], "-x", "c++", "-working-directory", str(directory)]
    if msvc:
        arguments.extend(("-fms-extensions", "-fms-compatibility", "-fdelayed-template-parsing"))
        arguments.extend(msvc_arguments(command[1:]))
    else:
        arguments.extend(clang_arguments(command[1:], directory, source))
    return directory, source, [*arguments, *analysis, str(source)]


class Clang:
    def __init__(self, library: Path):
        self.api = c.CDLL(str(library.resolve(strict=True)))
        for name, (result, *arguments) in CLANG_FUNCTIONS.items():
            function = getattr(self.api, "clang_" + name)
            function.restype = result
            function.argtypes = arguments

    def text(self, value: ClangString) -> str:
        try:
            return (self.api.clang_getCString(value) or b"").decode("utf-8", errors="replace")
        finally:
            self.api.clang_disposeString(value)

    def location(self, location: Location, *, spelling: bool = False) -> tuple[int | None, int, int]:
        file, line, column = Handle(), c.c_uint(), c.c_uint()
        locate = self.api.clang_getSpellingLocation if spelling else self.api.clang_getExpansionLocation
        locate(location, c.byref(file), c.byref(line), c.byref(column), None)
        return file.value, line.value, column.value

    def qualified_name(self, cursor: Cursor, name: str) -> str:
        parts = [name]
        parent = self.api.clang_getCursorSemanticParent(cursor)
        while parent.kind not in {CursorKind.TRANSLATION_UNIT, CursorKind.INVALID, 0}:
            if scope := self.text(self.api.clang_getCursorSpelling(parent)):
                parts.append(scope)
            parent = self.api.clang_getCursorSemanticParent(parent)
        return "::".join(reversed(parts))

    def parameter_names(self, cursor: Cursor) -> tuple[list[str], list[str]]:
        parameters = []
        templates = []
        failures = []

        @CursorVisitor
        def visit(child, _parent, _context):
            try:
                if child.kind == CursorKind.PARAMETER or child.kind in TEMPLATE_PARAMETERS:
                    if name := self.text(self.api.clang_getCursorSpelling(child)):
                        names = parameters if child.kind == CursorKind.PARAMETER else templates
                        names.append(name)
            except Exception as error:
                failures.append(error)
                return BREAK
            return CONTINUE

        self.api.clang_visitChildren(cursor, visit, None)
        if failures:
            raise failures[0]
        return parameters, templates

    def macro_parameters(self, unit: Handle, cursor: Cursor) -> list[str] | None:
        if not self.api.clang_Cursor_isMacroFunctionLike(cursor):
            return None
        tokens, count = c.POINTER(Token)(), c.c_uint()
        self.api.clang_tokenize(unit, self.api.clang_getCursorExtent(cursor), c.byref(tokens), c.byref(count))
        try:
            names = []
            # The macro name and opening parenthesis come before its parameters.
            for index in range(2, count.value):
                token = tokens[index]
                text = self.text(self.api.clang_getTokenSpelling(unit, token))
                if text == ")":
                    break
                if text not in {",", "..."} and self.api.clang_getTokenKind(token) != COMMENT_TOKEN:
                    names.append(text)
            return names
        finally:
            if tokens:
                self.api.clang_disposeTokens(unit, tokens, count)

    def declaration(self, unit: Handle, cursor: Cursor, path: str, location: tuple) -> dict | None:
        kind = cursor.kind
        if kind in DEFINITIONS:
            if not self.api.clang_isCursorDefinition(cursor):
                return None
        elif kind not in CALLABLES and kind not in OTHER_DECLARATIONS:
            return None
        if (
            kind == CursorKind.TYPE_ALIAS
            and self.api.clang_getCursorSemanticParent(cursor).kind == CursorKind.TYPE_ALIAS_TEMPLATE
        ):
            return None
        if self.location(self.api.clang_getCursorLocation(cursor), spelling=True) != location:
            return None
        name = self.text(self.api.clang_getCursorSpelling(cursor))
        if not name:
            return None
        macro = kind == CursorKind.MACRO
        parameters, templates = self.parameter_names(cursor)
        returns = None
        if macro:
            parameters = self.macro_parameters(unit, cursor)
        elif kind not in CALLABLES:
            parameters = None
        elif kind in {CursorKind.CONSTRUCTOR, CursorKind.DESTRUCTOR}:
            returns = False
        else:
            result = self.api.clang_getCanonicalType(self.api.clang_getCursorResultType(cursor))
            if result.kind not in UNRESOLVED_TYPES:
                returns = result.kind != VOID_TYPE
        file, line, _column = location
        start = self.api.clang_getRangeStart(self.api.clang_Cursor_getCommentRange(cursor))
        comment = self.text(self.api.clang_Cursor_getRawCommentText(cursor)) if self.location(start)[0] == file else ""
        return {
            "file": path,
            "line": line,
            "usr": self.text(self.api.clang_getCursorUSR(cursor)),
            "name": name if macro else self.qualified_name(cursor, name),
            "display": self.text(self.api.clang_getCursorDisplayName(cursor)),
            "macro": macro,
            "parameters": parameters,
            "templateParameters": templates,
            "returnsValue": returns,
            "comment": comment,
        }

    def skipped_lines(self, unit: Handle, file: int) -> list[list[int]]:
        ranges = self.api.clang_getSkippedRanges(unit, file)
        if not ranges:
            return []
        try:
            result = []
            for index in range(ranges.contents.count):
                skipped = ranges.contents.ranges[index]
                first = self.location(self.api.clang_getRangeStart(skipped))[1]
                last = self.location(self.api.clang_getRangeEnd(skipped))[1]
                if first and last >= first:
                    result.append([first, last])
            return result
        finally:
            self.api.clang_disposeSourceRangeList(ranges)

    def relative_header(self, file: int, directory: Path, roots: tuple[Path, ...]) -> str | None:
        for filename in (self.api.clang_getFileName, self.api.clang_File_tryGetRealPathName):
            if spelling := self.text(filename(file)):
                path = Path(os.path.abspath(directory / spelling))
                if path.suffix.lower() not in HEADER_SUFFIXES:
                    return None
                for root in roots:
                    if path.is_relative_to(root):
                        return path.relative_to(root).as_posix()
        return None

    def has_errors(self, unit: Handle) -> bool:
        for index in range(self.api.clang_getNumDiagnostics(unit)):
            diagnostic = self.api.clang_getDiagnostic(unit, index)
            try:
                if self.api.clang_getDiagnosticSeverity(diagnostic) >= DIAGNOSTIC_ERROR:
                    return True
            finally:
                self.api.clang_disposeDiagnostic(diagnostic)
        return False

    def collect(self, unit: Handle, directory: Path, roots: tuple[Path, ...]) -> tuple[list[dict], list[dict]]:
        headers = {}
        declarations = []
        failures = []

        @InclusionVisitor
        def include(file, _stack, _depth, _context):
            try:
                if not failures and file and (path := self.relative_header(file, directory, roots)):
                    headers[file] = path
            except Exception as error:
                failures.append(error)

        @CursorVisitor
        def visit(cursor, _parent, _context):
            try:
                location = self.location(self.api.clang_getCursorLocation(cursor))
                if path := headers.get(location[0]):
                    if declaration := self.declaration(unit, cursor, path, location):
                        declarations.append(declaration)
                    return RECURSE
                # An included header can appear inside a namespace from another file.
                return RECURSE if cursor.kind == CursorKind.NAMESPACE else CONTINUE
            except Exception as error:
                failures.append(error)
                return BREAK

        self.api.clang_getInclusions(unit, include, None)
        if not failures:
            self.api.clang_visitChildren(self.api.clang_getTranslationUnitCursor(unit), visit, None)
        if failures:
            raise failures[0]
        coverage = [{"file": path, "skipped": self.skipped_lines(unit, file)} for file, path in headers.items()]
        return coverage, declarations

    def scan_unit(
        self, index: int, directory: Path, source: Path, arguments: list[str], roots: tuple[Path, ...]
    ) -> dict:
        argv = (c.c_char_p * len(arguments))(*(argument.encode("utf-8") for argument in arguments))
        unit = Handle()
        error = self.api.clang_parseTranslationUnit2FullArgv(
            index, None, argv, len(argv), None, 0, DETAILED_PREPROCESSING_RECORD | SKIP_FUNCTION_BODIES, c.byref(unit)
        )
        try:
            if error or not unit.value or self.has_errors(unit):
                return {"unit": source.name, "status": "parse-error"}
            coverage, declarations = self.collect(unit, directory, roots)
            return {"unit": source.name, "status": "parsed", "headers": coverage, "declarations": declarations}
        finally:
            if unit.value:
                self.api.clang_disposeTranslationUnit(unit)


def read_json(path: Path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def scan(request_path: Path, plugin: Path) -> dict:
    request = read_json(request_path)
    if request.get("format") != "UMF.ModHeaderGenerationRequest" or request.get("schemaVersion") != 1:
        raise ValueError("Expected a UHT generation request")
    build_file = request_path.parent / request["buildInput"]
    build = read_json(build_file)
    project = build_file.parent / build["project"]
    entries = read_json(project.parent / build["compilationDatabase"])
    if not isinstance(entries, list):
        raise ValueError("Expected an array in the UBT compilation database")
    if not request.get("libclang"):
        raise ValueError("The UHT generation request does not identify a libclang library")
    roots = tuple(dict.fromkeys((plugin.absolute(), plugin.resolve(strict=True))))
    clang = Clang(request_path.parent / request["libclang"])
    index = clang.api.clang_createIndex(0, 0)
    if not index:
        raise RuntimeError("Could not create a libclang index")
    units = []
    analysis = build.get("analysisArguments", [])
    try:
        for entry in entries:
            try:
                directory, source, arguments = prepare_command(entry, analysis)
            except (OSError, ValueError, KeyError, TypeError):
                name = entry.get("file") if isinstance(entry, dict) else None
                units.append({"unit": Path(name).name if isinstance(name, str) else "", "status": "invalid-command"})
                continue
            units.append(clang.scan_unit(index, directory, source, arguments, roots))
    finally:
        clang.api.clang_disposeIndex(index)
    return {
        "format": "UMF.HeaderDocScan",
        "schemaVersion": 1,
        **{key: build[key] for key in ("target", "platform", "architecture", "configuration")},
        "units": units,
    }


if __name__ == "__main__":
    request_arg, plugin_arg = (Path(value) for value in sys.argv[1:])
    print(json.dumps(scan(request_arg, plugin_arg)))
