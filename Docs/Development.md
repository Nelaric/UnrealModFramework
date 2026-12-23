<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Development.zh-CN.md)

# Framework development

This guide covers building the framework tools and TestSuite, running checks for affected targets, and following repo conventions. UMF targets UE 5.6.1 and later, with UE 5.6.1 as the local development and Development CI baseline.

[Setup](#set-up-and-build) · [TestSuite](#run-testsuite) · [Local checks](#run-the-local-checks) · [Coding](#coding-standards) · [CI](#run-ci-and-qualify-a-release) · [API publishing](#api-documentation)

## Repository map

| Location | Responsibility |
| --- | --- |
| [ModFramework](../UnrealPlugins/ModFramework/) | `Source/Runtime/` holds `ExportMetadata`, `Core/HAL`, `ModAPI`, and `ModHost/` (split into archive admission, environment, and executors). `Source/Editor/` owns export tooling and UI; `Source/ModFrameworkUHT/` hooks into UHT. |
| [ModTool](../UnrealPlugins/ModFramework/Tools/Source/README.md) | Declaration analysis, host builds, SDK generation, and packaging templates. [CLI and artifacts](Reference/Tools.md) |
| [Runtime helpers](../UnrealPlugins/ModExtensions_Convenience/README.md) | The optional `ModConvenience` module owns dynamic bindings, asset discovery, save integration and connection checks. It consumes the existing runtime APIs. |
| [Distribution](../UnrealPlugins/ModExtensions_Distribution/) | Optional provider adapters, install management, profiles, settings, and publishing—independent from core. |
| [TestSuite](../TestSuite/) · [Scripts](../Scripts/) | UE integration host and test cases, repository checks, and release tooling. |
| [Docs](README.md) · [Contributing](../CONTRIBUTING.md) | Audience guides, [design contracts](Design.md), and branch/review rules. |

Prefer general mechanisms and clear conventions, leaving game-specific policy on the host side. Keep in mind that changing an export can ripple through generated artifacts, the author plugin, runtime execution, and existing `.mod` packages—trace the full chain and either keep public IDs, reflection names, and versioned boundaries compatible or supply a migration path.

## Set up and build

Install Python 3.12 and a native C++20 toolchain, then build `ModTool` from the repository root on the machine that runs the Unreal Editor:

| Host | Toolchain | Command |
| --- | --- | --- |
| Windows x64 | MSVC and Windows SDK | `.\UnrealPlugins\ModFramework\Tools\Build.bat` |
| Linux x64 | GNU C++ | `sh UnrealPlugins/ModFramework/Tools/Build.sh` |
| macOS x64 / ARM64 | AppleClang from Xcode or Command Line Tools | `sh UnrealPlugins/ModFramework/Tools/Build.sh` |

The build script compiles `UnrealPlugins/ModFramework/Tools/build/ModTool/` using the bundled CMake 4.4.5 CLI and your host C++20 toolchain, while UHT loads libclang 21.1.8 and its shared resource headers straight from `UnrealPlugins/ModFramework/Tools/ThirdParty/libclang/`. Both work offline.

Run `ModTool --help` to list command groups, `ModTool <group> --help` for commands in a group, and `ModTool <group> <command> --help` for named options. Syntax errors exit with code 64, and diagnostics go to stderr so callers can parse stdout cleanly.

`TestSuite` picks up `../UnrealPlugins` via `AdditionalPluginDirectories` and builds `ModFramework` and `ModExtensions_Distribution` straight from the repo. Delete any old generated copies of either plugin under `TestSuite/Plugins/` before building (back up local edits first if you installed them manually). Because UE 5.6's build tool only discovers managed build plugins in standard locations, the small `TestSuiteUHT` project registers the same exporter there.

Build `TestSuite` with your matching UE install (Windows x64 example):

~~~powershell
$engine = "C:/Program Files/Epic Games/UE_5.6"
$project = (Resolve-Path "TestSuite/TestSuite.uproject").Path
$build = Join-Path $engine "Engine/Build/BatchFiles/Build.bat"
& $build TestSuiteEditor Win64 Development "-Project=$project" -Architecture=x64
& $build TestSuite Win64 Development "-Project=$project" -Architecture=x64
~~~

On Linux x64 use `Engine/Build/BatchFiles/Linux/Build.sh`, and on Mac x64/ARM64 use `Engine/Build/BatchFiles/Mac/Build.sh`, passing `TestSuiteEditor` or `TestSuite`, `Linux` or `Mac`, `Development`, `-Project=<absolute TestSuite.uproject>`, and `-Architecture=x64` or `-Architecture=arm64`. See [Compatibility](Compatibility.md).

## Run TestSuite

Point `UMF_SDK` at the UE install root containing `Engine/` (on Windows, the runner can also detect the engine from the project's Engine association). Set `UMF_UBT_PLATFORM`, `UMF_UBT_ARCHITECTURE`, and `UMF_CONFIGURATION` if you want a build tuple other than the native Development default. Run the appropriate script from the repository root:

~~~sh
python TestSuite/RunEditorTest.py
python TestSuite/RunGameTest.py
~~~

Both scripts take no arguments and stage whatever inputs the selected cases need. Any assertion failure, discovery error, or missing prerequisite returns a nonzero exit code—use the reported case ID and diagnostics to tell them apart.

On Mac and iOS, the runner only picks up applicable `RegressionTests` and platform-specific cases. Placing cases directly under `TestScripts/Apple/`, `TestScripts/Mac/`, or `TestScripts/IOS/` restricts them (regressions included) to both Apple targets, macOS, or iOS respectively. Only use those directories for platform-specific behavior, and guard matching Unreal Automation registrations the same way.

### Prepare packaged Game fixtures

Game package tests run against a matching Cooked Game Stage plus `ModA`, `ModB`, and `ModC` packages. `.github/test-mod-release.json` pins the public `Nelaric/UMFCITestMod` fixture release (Windows and Linux Development Pak fixtures). The snippet below verifies the pinned manifest, target, and hashes and installs the Windows x64 fixture into a clean folder (swap `windows-x64` for `linux-x64` on Linux; the installer also recognizes `windows-arm64` and `linux-arm64`, though those aren't in UMF's Game target table):

~~~text
python -c "import json, sys; from pathlib import Path; sys.path.insert(0, str(Path('Scripts/CI').resolve())); from test_mod_release import install_release; install_release(json.loads(Path('.github/test-mod-release.json').read_text(encoding='utf-8')), 'windows-x64', Path('TestSuite/TestMods/Packages/Pak'))"
~~~

By default fixtures live under `TestSuite/TestMods/Packages`. If you already have another fixture there, install into a fresh parent directory and point `UMF_TEST_PACKAGING_ROOT` at it. Under `Pak/`, the runner expects `Hosts/<UBT-platform>/<architecture>/Stage/` with a sibling `AssetRegistry.bin`, plus `PrebuiltMods/` holding the fixture archives and `Assets.json`. Source fixtures live in `TestSuite/TestMods/Source/`. To build a replacement fixture release, use a matching staged game along with the publisher's packaging and signing flow.

### Add or update a case

Put Python test entry points under a test module's `Common/TestScripts/`, `Editor/TestScripts/`, or `Game/TestScripts/` (`Common` runs in both targets); case IDs come from the module, classification, and relative path. Shared C++ and Python helpers go in `TestSuite`'s `Common` or `Infrastructure`. Assert observable behavior and, where relevant, the exact rejection reason. Python unit tests outside TestSuite use `unittest` with `test_*.py` filenames—introducing another test framework requires maintainer approval.

### Verify WASM SDK changes

Build the host first, then generate the SDK for the matching Editor and run the relevant generation, packaging, and host tests with that build's receipts. Inspect `Native/Include/SDK/Public/`, the generated aliases, and `ModWasmTypes.json`. Compile guest code with the bundled compiler, test at least one WASM-only package plus affected mixed packages in a matching Game, and rebuild stale fixtures against the new SDK. Record compiler, Editor, Game, Cook, admission, and teardown coverage separately.

### Verify Blueprint behavior parents

Generate both the host and author SDK variants from the same exports and open the author project in the matching UE Editor. Subclass an exported behavior parent, compile a Blueprint with a Hook or Event override calling an exported API on **Self**, and package it with its extension manifest. Check that each author SDK type header defines its own class and includes its projected parent, and compile the host variant with the game headers present. Trigger the operation in game on a matching source, confirm nonmatching sources skip inherited overrides, and for `On` overrides verify a single **Next Mod Hook** call as well as missing/repeated continuation errors. Note which projects, UE targets, Cook paths, and load paths you ran.

## Run the local checks

Run the relevant checks from the repository root. Formatting relies on Python 3.12, clang-format 18.1.8, Ruff 0.11.13, and .NET SDK 10 (`dotnet tool restore` pulls CSharpier 1.3.0 from the repo manifest). Both public API checks run without building UE:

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

`check_text.py` checks file encodings and line endings; `check_format.py` checks C++, UE C#, and Python formatting; Ruff checks Python imports and lint rules; and the two API checks verify header coverage, consumer sections, and Doxygen style. Whenever API doc inputs change, regenerate the reference using the [command below](#api-documentation), and list the checks you ran and their results in your PR.

## Coding standards

Follow both these project rules and Epic's C++ coding standard. If they conflict, flag the exact rule—project exceptions need maintainer approval along with the reason, scope, and alternatives, while Epic's requirements still stand. [Epic C++ coding standard](https://dev.epicgames.com/documentation/unreal-engine/epic-cplusplus-coding-standard-for-unreal-engine)

### C++ and module boundaries

- Put project-owned non-reflected types and interfaces under `Mod::`. Declare reflected UE types at global scope with standard UE prefixes (`Nelaric` is optional globally and omitted inside `Mod::`), and watch for name collisions.
- Mark every project-authored `UCLASS`—including private, Editor, and test classes—with `MinimalAPI`. Never put class-level `*_API` macros on reflected class declarations; export only individual non-inline members needed across modules, and expose supported workflows to Blueprint.
- Keep public headers self-contained, and move implementation headers, concrete adapters, and vendor SDKs into private or optional modules. Only list a dependency as public in `.Build.cs` when public headers actually include it. Runtime must stay independent of Editor and game-specific modules, with no cyclic dependencies. Document each new module's role, dependencies, and supported targets.
- Use UE types on engine-facing boundaries, preserve C ABI types/layout/ownership on existing binary boundaries, and use the versioned wire types, bounded buffers, and opaque handles from [ModWasmProtocol.h](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModWASM/Public/ModWasmProtocol.h) across WASM. Favor typed constants and narrow interfaces; justify any new macro and follow Epic naming. Format C++ with clang-format and UE C# with CSharpier.

### Readability

Name variables for what they represent and lay out logic in execution order. Break up nested expressions with named intermediates when readers would otherwise have to unwind them mentally. Make compatibility rules explicit, and use language features where they make intent clearer.

### Public APIs, failures and Doxygen

Spell out ownership, calling/callback threads, scope, and teardown rules explicitly. Public async APIs call back on the Game Thread by default; give callers a cancellation handle, bounded work, a single terminal callback when supplied, and clear semantics for canceling after work has committed, keeping object lifetimes safe across async work and teardown. Return structured, stable errors for bad external input, version mismatches, and I/O failures, reserving assertions for internal invariants. Call out any public API, package, or ABI version change and observable side effects.

Put consumer-facing methods in the first `public:` section right after the class declaration and reflection macro, and place framework integration or Unreal lifecycle methods in the immediately following `public:` section with no other access specifier in between. Keep implementation details `private` or `protected`. Remember that framework integration hooks do not imply authorization.

Document public declarations per the contract and Doxygen guides: [Header file documentation standard](CodingStandards/HeaderDocumentation.md) · [Interface contracts and validation responsibility](CodingStandards/ValidationResponsibility.md) · [Source code commenting standard](#source-code-commenting-standard).

### Source code commenting standard

The [full standard](Development/SourceComments.md) details L0–L5 documentation levels, required contracts, semantic tags, ABI/concurrency examples, exceptions, and review rules. Put the authoritative contract on the declaration and explain non-obvious implementation decisions right next to the code.

### Documentation conventions

- Use [Docs/README.md](README.md) as the entry point: keep step-by-step workflows in the guides, shared keys/CLI reference under `Reference/`, and internals in [Design](Design.md). For every operation, state who owns it, its prerequisites, inputs, outcomes, and failure paths.
- Keep English `.md` and Simplified Chinese `.zh-CN.md` files paired. Leave public identifiers, code, and filenames untouched, prefer relative links within the same language, and clearly mark tutorial examples as depending on real game exports.
- Because `Docs/API` and `Docs/CodingStandards` feed into Doxygen, link outside those folders using absolute GitHub URLs. Keep both SDK READMEs self-contained so every local link works inside the distributed plugin.

### Runtime performance and security

Never run blocking I/O on Tick, network callbacks, or other hot paths. Put hard bounds on allocations, work, queues, timeouts, and retries—only retry idempotent operations and propagate cancellation where supported. Respect UE replication, stop callbacks before their owner tears down, and document costs and bounds for any hot-path exception.

Treat all Mod files, configs, and remote data as untrusted: validate limits, paths, identities, and grants at the boundary. Keep credentials and personal data out of artifacts and logs, authorize and audit sensitive operations without logging secrets, and prefix project console commands with `ng.`.

### Python

Use 4-space indentation with the pinned Ruff formatter and import sorting. CI runs Python 3.12, while packaging scripts and `TestSuite/TestMods/Source/AuthorAssets.py` also target Python 3.11. Keep existing entry points and test IDs stable.

Annotate inputs and return types accurately on new or modified public interfaces (reserving `Any` for genuinely arbitrary values) and write clear English PEP 257 docstrings. Prefer explicit imports and the standard library, justifying any wildcard import or Ruff suppression. Structure CLI scripts with a `main()` guard, explicit text encodings, context managers for resources, nonzero exit codes with stderr diagnostics on failure, and argument lists for subprocesses (only using a shell when shell semantics are genuinely needed). [PEP 8](https://peps.python.org/pep-0008/) · [PEP 257](https://peps.python.org/pep-0257/)

### Copyright and file format

Put `Copyright (c) <first-publication year> Nelaric Contributors` in the first legal comment slot (keeping required shebangs or directives on line 1; formats without comments rely on the repo notice). Keep license text and third-party attribution intact.

Markdown, C++ source/headers, UE C#, and the root `LICENSE` use UTF-8 with BOM and CRLF (C++ and UE C# use 4-column tabs). Python, JSON, YAML, INI, and tool configs use UTF-8 without BOM and LF. End every file with a newline and strip trailing whitespace.

## Run CI and qualify a release

CI checks naming, formatting, Python lint/tests, workflow configs, API docs, and native tools on pull requests to `main`. Under **Settings → Actions → General**, enable **Require approval for all external contributors**—GitHub decides when approval is needed based on the PR author and event trigger (repo/org members may be exempt).

When a PR shows **Awaiting approval**, inspect **Files changed** (especially workflows, build scripts, and tests), then open **Merge status** and click **Approve workflows to run**. GitHub holds the whole workflow until approved, and new pushes require fresh review before re-approval; normal merge review remains separate.

In the PR's **Checks** tab, the three Editor jobs and five Game jobs run under the same **CI** workflow alongside Quality and Native Tools for internal, fork, and Dependabot PRs alike. The required **CI Result** check needs the full matrix to pass for the current merge commit—if `main` advances, update the PR branch to refresh it.

**SDK Access** runs separately on `main` and serves only encrypted SDK assets. As each platform runner starts, it requests its own files; the helper checks the run, attempt, job, and candidate, then encrypts the installer files and short-lived download URLs to that job's public key. The client checks the issuer and digests and wipes the private key before building, and re-runs generate fresh requests. If SDK setup fails, check **Receive SDK** on the failing job alongside the matching **SDK Access** run in Actions.

Keep the `development-engine` environment restricted to `main`, storing `UMFCI_READ_TOKEN` there with read-only access to the private SDK repo. The helper must never run PR code. Because approved builds can read the installed SDK, review how changes interact with it and what artifacts they upload—never log signed URLs or upload the SDK, keys, or decrypted manifests.

For any release, record the exact engine build, platform, configuration, and test outcomes. Qualify package loading, World behavior, and teardown against actual staged games and author SDK builds, testing each shipped backend and renderer. Development CI's Development targets and prebuilt Pak fixtures only cover their own combinations.

## API documentation

Put Doxygen 1.18.0 on `PATH`, run the command below from the repository root with Python 3.12, and open `.tools/api-docs/html/index.html`. By default, Doxygen warnings fail the build. Check out the exact commit or tag if you want docs for a different revision:

~~~sh
python Scripts/run_doxygen.py
~~~

GitHub Pages builds in publish mode (`python Scripts/run_doxygen.py --publish`) from `main` pushes or manual runs whenever `API_PAGES_ENABLED=true`, using GitHub Actions as the Pages source. `Nelaric/nelaric.github.io` owns `docs.nelaric.com`, and this repo inherits it under its repository path—leave the repository's own custom domain unset.

For initial org-site setup, publish `Setup/OrganizationPages/` at the root of the organization site repo's default branch (preserving unrelated routes), point the `docs` CNAME at `nelaric.github.io`, and turn on HTTPS once verified. The project root redirects to `API/`. [Published API](https://docs.nelaric.com/UnrealModFramework/API/)
