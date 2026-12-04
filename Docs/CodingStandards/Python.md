<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Python.zh-CN.md)

# Python Coding Standards

These rules apply to project-authored Python, including build and CI scripts, tests, and standalone tools. Correctness, compatibility with the script's supported runtimes, and maintainability take precedence over style. **Must**, **Should**, and **May** have the meanings defined in the [coding standards index](../CodingStandards/README.md). [PEP 8](https://peps.python.org/pep-0008/) · [PEP 257](https://peps.python.org/pep-0257/) · [Ruff](https://docs.astral.sh/ruff/)

## Formatting and layout

- **Must** use the Ruff Formatter version pinned in `ruff.toml`. Its output governs layout, with a target width of 120 characters, spaces-only indentation of four spaces, and a preference for double quotes. Let the formatter handle escapes and quote choices.
- **Must** use UTF-8 without a BOM, LF line endings, a final newline, and no trailing whitespace.
- **Should** use a trailing comma when a structure should stay expanded and prefer implicit continuation inside delimiters to backslash continuation.
- **Must** leave visual alignment to the formatter. Avoid manually aligning assignments, dictionary entries, or arguments, and keep related statements together with purposeful blank lines. Omit decorative separators.

## Names and types

- **Must** use `snake_case` for modules, functions, methods, and variables, `PascalCase` for classes and types, and `UPPER_SNAKE_CASE` for constants. Prefix non-public members with one underscore. Choose names that describe their purpose and avoid unclear abbreviations and type prefixes.
- **May** retain names required by an existing external API, script entry point, or TestSuite test ID.
- **Must** provide accurate parameter and return annotations for new or changed public interfaces. Use `Any` only where the contract genuinely permits arbitrary values. Annotations must describe the actual types.
- **Should** use built-in generics such as `list[str]` and unions such as `Path | None` when supported by the script's runtimes.
- **Must** verify syntax and standard-library APIs against the script's supported interpreters. Ruff defaults to the Python 3.12 used by CI. Packaging scripts and the editor asset-authoring script target Python 3.11 to support their documented runtimes, including UE's bundled interpreter.

## Imports and dependencies

- **Must** let Ruff sort imports into standard-library, third-party, and project-local groups. Use explicit imports. A wildcard import requires a documented technical reason.
- **Should** prefer the standard library and keep simple scripts small. Add a runtime dependency, framework, or abstraction only when it addresses a concrete need.

## Comments and documentation

- **Must** follow PEP 257 for docstrings and write comments and docstrings in clear English. Document the purpose and contract of public interfaces, including significant parameters, return values, and exceptions callers need to handle.
- **Should** use comments to explain design decisions, constraints, and surprising behavior. Omit comments and docstrings that merely restate the code.
- **Must** keep the project copyright notice in the first legal comment position. For executable scripts with a shebang, the notice goes directly below it. [Copyright notices](BuildAndReview.md#copyright-notices)

## Scripts and errors

- **Must** put executable entry logic in `main()` and call it under `if __name__ == "__main__":`.
- **Should** use `pathlib` for filesystem paths and `argparse` for complex command lines.
- **Must** specify the encoding for text I/O and use context managers for files and other resources that need cleanup. Catch specific exceptions at a level that can handle them or report a useful error. Ignoring an exception requires a reason.
- **Must** return a nonzero exit status when a command fails and send actionable diagnostics to standard error.
- **Should** pass subprocess arguments as a sequence. Use `shell=True` only when shell semantics are required.
- **Must** keep credentials, tokens, machine-specific paths, and other sensitive configuration out of source. Support Windows, Linux, and macOS unless the script has a documented platform restriction.

## Automated tests

- **Must** use the existing `unittest` suite for Python unit tests and name their files `test_*.py`. Follow the established TestSuite discovery convention for Unreal test cases. Adding another test framework requires explicit approval.
- **Should** cover observable behavior, relevant failure paths, and boundary conditions. Prefer cases that exercise distinct behavior.
