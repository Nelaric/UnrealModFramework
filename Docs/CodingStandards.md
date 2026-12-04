<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](CodingStandards.zh-CN.md)

# Coding standards

Follow project rules and Epic's Unreal C++ standard together. Report a conflict with the exact requirements before proceeding. A project exception needs a reason, affected scope, alternatives and maintainer approval. Epic requirements still apply. [Epic C++ coding standard](https://dev.epicgames.com/documentation/unreal-engine/epic-cplusplus-coding-standard-for-unreal-engine)

## C++ and module boundaries

- Use `Mod::` for project-owned non-reflected C++ interfaces and types. Declare reflected types at global scope and keep Unreal type prefixes. `Nelaric` is optional for global names and omitted within `Mod::`. Check engine and project name collisions.
- Every project-authored `UCLASS` explicitly uses `MinimalAPI`, including private, Editor and test classes. Export only the individual non-inline members needed across modules. Keep class-level `*_API` macros off reflected class declarations. Expose functions to Blueprint only for supported use cases.
- Keep public headers self-contained, with dependencies limited to the declaration. Put concrete integrations, vendor SDKs and implementation headers in private or optional modules. Mark a dependency public in `.Build.cs` only if a public header needs it. Keep Runtime independent of Editor and game-specific modules, and prohibit cycles. Document responsibility, direct dependencies and supported targets when adding a module. [Architecture](Architecture.md)
- Use UE types for UE-facing interfaces and the released C ABI types for independent native extensions. Prefer typed constants and narrow interfaces. Justify new project macros and follow Epic's naming rule. Use clang-format for C++ and CSharpier for UE C# build scripts. [Repository checks](DevelopmentWorkflow.md#local-checks)

## Public API and Doxygen

- Design explicit ownership, calling and callback threads, scope and shutdown. Keep async terminal callbacks on the Game Thread by default. Give async callers a cancellation handle, bounded work and exactly one applicable terminal callback if supplied. Document cancellation when work is already committed. Keep objects safe across async work and teardown.
- Return structured, stable errors for invalid external inputs, incompatible data and failed I/O. Use assertions for internal invariants. Report observable side effects and version changes in public API, package and native ABI reviews.
- Put consumer operations in the first `public:` section after the class opening and reflection macro. If the class exposes framework integration and Unreal lifecycle methods, put them in the next `public:` section with no intervening access specifier. Keep implementation details private or protected. Internal integration conventions do not confer authorization.
- Start public headers with a Doxygen `@file` after the copyright notice. Document the consumer-facing surface in English, including Blueprint entry points, types, values and declarations that consumers or derived types rely on. Document ownership, thread, lifetime, meaningful parameters and results, failure and cancellation where applicable. Keep contracts on the declaration. See the enforcement scripts for comment forms and limits. [Public documentation check](../Scripts/check_public_docs.py) · [Doxygen style check](../Scripts/check_doxygen_style.py)

## Runtime cost and security

Keep blocking I/O off Tick, network callbacks and other hot paths. Bound allocations, work, queues, timeouts and retries. Retry only repeatable operations and propagate cancellation where supported. Preserve UE replication and shut down callbacks before their owner. Document and justify any hot-path exception.

Treat input from Mod files, configurations and remote peers as untrusted. Validate limits, paths, identities and grants at the appropriate boundary. Keep credentials and personal data out of logs and distributed artifacts. Verify authorization and audit sensitive operations without recording secret material. Use `ng.` for project-defined console commands.

## Python

- Follow the pinned Ruff configuration and supported interpreters. CI uses Python 3.12. The packaging scripts and `TestSuite/TestMods/Source/AuthorAssets.py` support Python 3.11. Existing external entry points and test IDs retain their names. [Ruff configuration](../ruff.toml)
- Use standard Python naming and provide accurate input and result annotations on new or changed public interfaces. Use `Any` only for genuinely arbitrary values. Document the observable contract in clear English and keep docstrings consistent with PEP 257. Use explicit imports and justify any wildcard import or Ruff suppression. Prefer the standard library. [PEP 8](https://peps.python.org/pep-0008/) · [PEP 257](https://peps.python.org/pep-0257/)
- Put command entry logic in `main()` under the module entry guard. Specify text encoding, close resources with context managers, handle errors at the appropriate boundary and return nonzero status with diagnostics on stderr when a command fails. Keep command-line behavior and exit codes stable. Use argument sequences for child processes and a shell only when its semantics are required.
- Use `unittest` for the existing Python test suite, and the established discovery convention for TestSuite. Cover observable behavior and relevant failure and boundary cases. A new test framework requires maintainer approval. [Development workflow](DevelopmentWorkflow.md#run-testsuite)

## Copyright and files

Use `Copyright (c) <first-publication year> Nelaric Contributors` in the first legal comment position of every project-authored file. Keep a required shebang or directive first. Preserve existing license text and third-party attribution. Strict formats without comments use the repository notice for attribution. Follow the repository's EditorConfig and text check for encoding, line endings and BOM handling. [EditorConfig](../.editorconfig) · [Text check](../Scripts/check_text.py) · [Notices](../NOTICE.md)
