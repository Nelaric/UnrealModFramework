<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Development.zh-CN.md)

# Framework development

Build the framework tools and TestSuite, run checks for the affected targets, and follow the project rules below. The framework targets UE 5.6.1 and later. Local development and Development CI use UE 5.6.1 as the baseline.

## Set up and build

Use Python 3.12 and a native C++20 toolchain. From the repository root, run Setup for the build computer.

| Host | Toolchain | Command |
| --- | --- | --- |
| Windows | MSVC and Windows SDK | `.\Setup.bat` |
| Linux | GNU C++ | `sh Setup.sh` |
| macOS | AppleClang from Xcode or Command Line Tools | `sh Setup.sh` |

Setup uses CMake 3.20 or later. Its first dependency download requires network access. It verifies the dependency packages, prepares libclang with its matching resource headers and builds the Release C++ tools ModHeaderTool, ModSourceTool, ModBuildTool and ModSDKTool under `ModRuntime/Tools/build/<tool>/`.

Run `python Setup/ConfigureTestSuite.py` from the repository root. This installs the current distribution as `TestSuite/Plugins/ModRuntime`. Rerun it after changing the plugin or tools. If it reports a manually installed copy, move that copy before staging the repository distribution.

Build TestSuite with the matching UE installation. This example is for Windows x64.

~~~powershell
$engine = "C:/Program Files/Epic Games/UE_5.6"
$project = (Resolve-Path "TestSuite/TestSuite.uproject").Path
$build = Join-Path $engine "Engine/Build/BatchFiles/Build.bat"
& $build TestSuiteEditor Win64 Development "-Project=$project" -Architecture=x64
& $build TestSuite Win64 Development "-Project=$project" -Architecture=x64
~~~

On Linux or Mac run the corresponding engine build script at `Engine/Build/BatchFiles/Linux/Build.sh` or `Engine/Build/BatchFiles/Mac/Build.sh`. Pass `TestSuiteEditor` or `TestSuite`, the platform, `Development`, `-Project=<absolute TestSuite.uproject>` and `-Architecture=x64` or `-Architecture=arm64`. Use platform `Linux` for Linux x64, `LinuxArm64` for Linux ARM64, and `Mac` for either Mac architecture.

## Run TestSuite

Set `UMF_SDK` to the UE installation root containing `Engine/`. Windows can also discover the engine from the project's Engine association. Set `UMF_UBT_PLATFORM`, `UMF_UBT_ARCHITECTURE` and `UMF_CONFIGURATION` when selecting a build tuple other than the native Development default. Use the entry point for the target under test from the repository root.

~~~sh
python TestSuite/RunEditorTest.py
python TestSuite/RunGameTest.py
~~~

The scripts take zero arguments and prepare inputs required by the selected cases. Use the reported case ID and diagnostics to distinguish a failed assertion from discovery or prerequisite failures. Any of those produces a nonzero exit.

### Prepare packaged Game fixtures

Game package cases run against a matching Cooked Game Stage and signed ModA, ModB and ModC packages. The release pin in `.github/test-mod-release.json` specifies the public `Nelaric/UMFCITestMod` fixture release. It supplies Windows and Linux Development Pak fixtures. For example, the command below checks the pinned manifest, target and digests and installs the Windows x64 fixture into a fresh directory. Choose `windows-arm64`, `linux-x64` or `linux-arm64` for the other available targets.

~~~text
python -c "import json, sys; from pathlib import Path; sys.path.insert(0, str(Path('Scripts/CI').resolve())); from test_mod_release import install_release; install_release(json.loads(Path('.github/test-mod-release.json').read_text(encoding='utf-8')), 'windows-x64', Path('TestSuite/TestMods/Packages/Pak'))"
~~~

The default fixture root is `TestSuite/TestMods/Packages`. If it already contains a different fixture, install into a fresh parent and set `UMF_TEST_PACKAGING_ROOT` to that parent. Under `Pak/`, the runner expects `Hosts/<UBT-platform>/<architecture>/Stage/` and its sibling `AssetRegistry.bin`, plus `PrebuiltMods/` with the signed archives and `Assets.json`. Keep source fixtures in `TestSuite/TestMods/Source/`. Use a matching staged game and the publisher's format and signing pipeline when producing a replacement fixture release.

### Add or update a case

Put the Python entry point in the test module's `Common/TestScripts/`, `Editor/TestScripts/` or `Game/TestScripts/` directory. `Common` runs in both targets. The case ID is derived from the module, classification and relative path. Put shared C++ and Python utilities in TestSuite's `Common` or `Infrastructure`. Assert the observable behavior and exact rejection reason where relevant. Python unit tests outside TestSuite use `unittest` and `test_*.py`. Adding a test framework requires maintainer approval.

### Verify Native SDK changes

Build TestSuite's host first, then publish the matching SDK. Run the generation and native host cases against that host's receipts. Inspect the SDK's `Native/Include/SDK/Public/` and compile the source Mod with its SDK-managed compiler. For a packaged integration run, rebuild out-of-date Mod fixtures against the matching release and exercise the loaded Mods through the Game target. Record standalone compiler runs, Editor and Game results, and the exact Cook, load and teardown combinations exercised.

### Verify Blueprint behavior parents

Build both the host and author SDK variants from the same exports and open the author project with the matching UE Editor. Pick the exported behavior parent, compile a Blueprint with an implemented Hook or Event that calls an exported API on Self, and package the Blueprint with its extension manifest. Verify that each author SDK type header defines its own class and includes its projected parent. Compile the host variant with the game headers present. Exercise the corresponding operation on a matching source in the game and confirm that nonmatching sources skip inherited overrides. For an On override, verify one **Next Mod Hook** call and check missing or repeated calls against the existing continuation rules. Record which projects, UE targets and Cook and load paths were exercised.

## Run the local checks

Run commands related to the change from the repository root. Formatting checks use Python 3.12, clang-format 18.1.8, Ruff 0.11.13 and .NET SDK 10. `dotnet tool restore` installs CSharpier 1.3.0 from the repository manifest. The two API checks below can run without building UE.

~~~sh
python -m pip install clang-format==18.1.8 ruff==0.11.13
dotnet tool restore
python Scripts/check_text.py
python Scripts/check_format.py
ruff check --config ruff.toml .
python Scripts/check_public_docs.py
python Scripts/check_doxygen_style.py
python -m unittest discover -s Scripts -p 'test_*.py'
~~~

`check_text.py` checks encoding and line endings. `check_format.py` checks C++, UE C# and Python formatting. Ruff checks Python imports and lint rules. The public API checks validate header coverage, consumer sections and Doxygen style. Regenerate the reference when its inputs change using the [generation command](#api-documentation). Report the checks actually run and their results in the PR.

## Coding standards

Use the project rules and Epic's C++ standard together. Report conflicts with the exact requirements. An exception requires maintainer approval and a description of its reason, scope and alternatives. Epic requirements still apply. [Epic C++ coding standard](https://dev.epicgames.com/documentation/unreal-engine/epic-cplusplus-coding-standard-for-unreal-engine)

### C++ and module boundaries

- Use `Mod::` for project-owned non-reflected interfaces and types. Declare reflected types at global scope and retain UE type prefixes. `Nelaric` is optional for global names and omitted within `Mod::`. Check for name collisions.
- Every project-authored `UCLASS`, including private, Editor and test classes, explicitly uses `MinimalAPI`. Keep class-level `*_API` macros off reflected class declarations. Export only individual non-inline members required across modules. Expose supported workflows to Blueprint.
- Keep public headers self-contained. Put implementation headers, concrete integrations and vendor SDKs in private or optional modules. Mark dependencies public in `.Build.cs` only if public headers require them. Runtime stays independent of Editor and game-specific modules. Prohibit cycles. Record a new module's responsibility, dependencies and supported targets.
- Use UE types for UE-facing interfaces and released C ABI types for independent native extensions. Prefer typed constants and narrow interfaces. Justify new project macros and use Epic naming. Use clang-format for C++ and CSharpier for UE C#.

### Public APIs, failures and Doxygen

Design ownership, calling and callback threads, scope and shutdown explicitly. Public asynchronous operations default to Game Thread callbacks. Give callers a cancellation handle, bounded work and one applicable terminal callback if supplied. State what cancellation means once work commits. Keep object lifetimes safe across asynchronous work and teardown. Return structured, stable errors for invalid external input, incompatibility and failed I/O. Assertions protect internal invariants. Report public API, package and ABI version changes and observable side effects.

Place consumer operations in the first `public:` section after the class opening and reflection macro. Put any framework integration and Unreal lifecycle methods in the next `public:` section without an intervening access specifier. Keep implementation details private or protected. Framework integration conventions do not grant authorization.

Document public declarations using the coverage and Doxygen rules below. [Comments and documentation](#comments-and-documentation)

### Comments and documentation

Write project-authored source comments and docstrings in English. Explain the design intent and constraints a reader needs to call or change the code safely. Keep each shared contract in its owning documentation or declaration and link to it from other places that depend on it.

| Level | Location | What to document |
| --- | --- | --- |
| L0 | Project architecture | Maintain the project-wide architecture, component dependencies, lifecycle and trust boundaries. For significant decisions, record the context, alternatives, rationale and consequences in the design guide or an architecture decision record (ADR). Link to the decision from affected modules. [Framework design](Design.md) |
| L1 | Subsystem or module `README.md` | Maintain a README alongside each major subsystem, module, shared library or standalone tool. Describe its responsibilities and scope boundaries, entry points, dependencies and supported targets. Record any lifecycle, threading rules or invariants that consumers rely on. |
| L2 | File header | Put Doxygen `@file` immediately after the copyright notice in public headers. Add a brief purpose and any file-wide constraints when they help readers understand the file's role. Prefer a short header for core implementation files with non-obvious roles or dependencies. Use Git for authorship and change history. |
| L3 | Type or interface declaration | Document public and cross-module types, interfaces, data structures and exposed values. Document internal types with non-obvious contracts. State the ownership, lifetime and invalidation, thread safety and required threads, reentrancy, invariants and compatibility that apply. |
| L4 | Function or method declaration | Document consumer and Blueprint entry points, SDK and cross-module calls, declarations relied on by consumers or derived types, and internal functions with non-obvious contracts. Record meaningful inputs, results, preconditions, postconditions, failures, side effects and cancellation. For self-explanatory internal helpers, names and types can carry the contract. |
| L5 | Local implementation | Put a comment next to the code it explains when a design choice, limit, ordering rule or workaround needs context. Use a semantic tag when it helps readers find the constraint. |

#### C++ API comments

Put declaration comments before the declaration, except for short `///<` comments on values or fields. Use `///` for a single-line declaration comment and a tagged `/** ... */` block for a multiline declaration comment. Keep `///` and block content lines to at most 75 characters and start each block paragraph with an `@` tag. Limit `///<` content to 25 characters and align those comments within an enum. If any enum value needs a longer comment, use leading comments for all values in that enum.

Use standard Doxygen tags to express the applicable contract. Describe parameters and results with `@param` and `@return`, and use `@pre`, `@post`, `@note`, `@warning` or `@see` when they convey additional requirements. Use `@par` for a named section such as threading. Include a replacement or migration path with `@deprecated`. [Directory watcher declaration](../ModRuntime/Source/Runtime/Core/HAL/Public/ModDirectoryWatcher.h)

~~~cpp
/** @brief Starts a watch, replacing any previous registration.
 * @param Directory Absolute path of an existing directory.
 * @return Whether the native watch started.
 *
 * @par Threading
 * Start, read, and stop the watch from the same thread.
 */
bool Start(const FString& Directory);
~~~

#### Contracts at framework boundaries

| Boundary | Contract to record |
| --- | --- |
| Mod loading and World lifecycle | Admission, registration, readiness, shutdown and unload order. When callbacks, handles and scopes become valid and when they expire. |
| Native SDK and released C ABI | ABI versions, compatibility rules, required layouts and calling conventions. Which side allocates, owns and releases memory or handles. |
| Hooks, Events and Blueprint APIs | Calling and callback threads, dispatch order, reentrancy, cancellation and continuation requirements where applicable. |
| Package formats, protocols and configuration | Schema or protocol versions and compatibility. Configuration defaults, precedence and migration. Timeouts and retry semantics for cross-process protocols. |
| ModxxxTool command-line interfaces | Accepted arguments, exit codes, standard output, standard error and any format consumed by another tool. |
| External inputs and permissions | Trust boundaries, validation requirements, required grants and rejection behavior. |

When a failure can occur after work begins, state which effects may already have committed, what is rolled back, and whether retry is safe. Keep SDK and package contract changes in sync with their design and consumer documentation.

#### Implementation comment tags

Use `TAG:` in an ordinary implementation comment when a tag helps locate the concern, for example `// LOCKING:` in C++ or `# LOCKING:` in Python.

| Tags | Meaning |
| --- | --- |
| `NOTE`, `RATIONALE`, `SEE` | Important context, reasons for a decision and references to related code or documentation. |
| `INVARIANT`, `LOCKING`, `LIFETIME`, `OWNERSHIP` | Conditions that must hold, lock scope or order, resource validity and ownership. |
| `WARNING`, `SAFETY`, `SECURITY` | Risks when calling or changing code, safety assumptions and trust boundaries. |
| `PERF`, `COMPAT`, `ABI` | Reasons for performance choices, compatibility requirements and binary interface constraints. |
| `TODO`, `FIXME`, `WORKAROUND` | Deferred work, known defects and temporary accommodations for external issues. |

Give `TODO` and `FIXME` an Issue number and a specific action. Use forms such as `TODO(#123):` and `FIXME(#123):`. For a `WORKAROUND`, record the trigger or affected version, the condition for removal and the upstream issue when available.

Keep comments and linked documentation in sync when a contract changes. Let the complexity of the contract determine how much detail to write. In review, check whether the documented guarantees match the behavior and give callers enough information. Apply the existing public API and Doxygen checks to the relevant changes. When improving existing code, prioritize boundaries that other components or Mod authors rely on. [Local checks](#run-the-local-checks)

### Runtime performance and security

Keep blocking I/O off Tick, network callbacks and other hot paths. Bound allocations, work, queues, timeouts and retries. Retry only safe-to-repeat operations and propagate cancellation where supported. Preserve UE replication and stop callbacks before their owner shuts down. Document cost and bounds for hot-path exceptions.

Treat Mod files, configurations and remote data as untrusted. Validate limits, paths, identities and grants at their boundary. Keep credentials and personal data out of artifacts and logs. Authorize and audit sensitive operations without recording secret material. Use the `ng.` prefix for project console commands.

### Python

Use four-space indentation, the pinned Ruff formatter and import sorting. CI uses Python 3.12. Packaging scripts and `TestSuite/TestMods/Source/AuthorAssets.py` also target Python 3.11. Keep existing entry points and test IDs stable.

Provide accurate input and result annotations for new or changed public interfaces. Use `Any` for genuinely arbitrary values. Write clear English contract documentation using PEP 257 docstrings. Use explicit imports, justify a wildcard or Ruff suppression and prefer the standard library. Use a `main()` entry point under the module entry guard, specify text encoding, close resources with context managers, and report command failures through a nonzero exit and stderr diagnostics. Pass argument sequences to child processes and use a shell only when shell semantics are needed. [PEP 8](https://peps.python.org/pep-0008/) · [PEP 257](https://peps.python.org/pep-0257/)

### Copyright and file format

Use `Copyright (c) <first-publication year> Nelaric Contributors` in the first legal comment position. Keep a required shebang or directive first. Use the repository notice for formats that forbid comments. Preserve license text and third-party attribution.

Project Markdown, C++ source and headers, UE C# and the root license use UTF-8 with BOM and CRLF. C++ and UE C# use tabs with a width of four. Python, JSON, YAML, INI and tool configuration use UTF-8 without BOM and LF. Use a final newline and omit trailing whitespace.

## Run CI and qualify a release

Development CI starts on PR candidates targeting `main`. Code Quality checks naming, text, copyright, formatting, Python, workflow configuration and API docs. Native Tools builds and checks the C++ tools. Authorized engine jobs build and test Windows and Linux x64 Editors and Windows and Linux x64 and ARM64 Game targets. Matching Editor jobs publish verified prerequisites before Game jobs finish. macOS jobs are paused. The main ruleset requires **Code Quality** and **Development Result** for the exact candidate.

Configure the `development-engine` environment for authorized PR merge refs and deployments, and limit `UMFCI_READ_TOKEN` to read access to the private engine SDK release. To validate a fork, review the exact merge candidate and its workflow and build scripts first. Use an authenticated GitHub CLI with Maintain or Admin permission from a trusted checkout.

~~~text
python Scripts/CI/approve_development.py <PR-number> <reviewed-merge-SHA>
~~~

Review the new candidate if its SHA changes. Record the tested engine, platform, configuration and results for a release. Use actual staged game and authoring SDK runs to qualify the target's package loading, World behavior and teardown. Test the selected backend and renderer on each published combination. Development CI's Development targets and the prebuilt Pak fixtures cover their own combinations.

## API documentation

Put Doxygen 1.18.0 on `PATH` and run the following from the repository root with Python 3.12. Open `.tools/api-docs/html/index.html`. The default build treats Doxygen warnings as errors. Regenerate from the exact commit or tag when consulting a different framework revision.

~~~sh
python Scripts/run_doxygen.py
~~~

API Pages uses publishing mode (`python Scripts/run_doxygen.py --publish`). GitHub Actions builds and deploys the reference from `main` pushes or manual workflow runs when `API_PAGES_ENABLED=true`. The project uses GitHub Actions as its Pages source. The organization site `Nelaric/nelaric.github.io` owns `docs.nelaric.com` and the project inherits its domain with its repository path. Leave the project's own custom domain unset.

For initial organization setup, publish the files in `Setup/OrganizationPages/` from the organization site repository's default branch root. Preserve unrelated routes on an existing site. Point the `docs` CNAME record to `nelaric.github.io` and enable HTTPS after domain validation. The framework's project root redirects to `API/`. [Published API](https://docs.nelaric.com/UnrealModFramework/API/)
