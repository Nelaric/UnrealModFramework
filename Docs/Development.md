<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Development.zh-CN.md)

# Framework development

Build the framework tools and TestSuite, run checks for the affected targets, and follow the project rules below. The framework targets UE 5.6.1 and later. Local development and Development CI use UE 5.6.1 as the baseline.

[Setup](#set-up-and-build) · [TestSuite](#run-testsuite) · [Local checks](#run-the-local-checks) · [Coding](#coding-standards) · [CI](#run-ci-and-qualify-a-release) · [API publishing](#api-documentation)

## Repository map

| Location | Responsibility |
| --- | --- |
| [ModFramework](../UnrealPlugins/ModFramework/) | `Source/Runtime/` contains `ExportMetadata`, `Core/HAL`, `ModAPI` and `ModHost/`. The latter separates archive admission, environment and executors. `Source/Editor/` owns exports and UI. `Source/ModFrameworkUHT/` connects UHT. |
| [ModTool](../UnrealPlugins/ModFramework/Tools/Source/README.md) | Analysis, host builds, SDK generation and packaging templates. [CLI and artifacts](Reference/Tools.md) |
| [Distribution](../UnrealPlugins/ModExtensions_Distribution/) | Optional provider adapters, installation management, profiles, settings and publishing. The core runs independently. |
| [TestSuite](../TestSuite/) · [Scripts](../Scripts/) | UE integration host and test cases, repository checks and release tooling. |
| [Docs](README.md) · [Contributing](../CONTRIBUTING.md) | Audience guides, [design contracts](Design.md), branch and review policy. |

Favor reusable mechanisms and predictable conventions. Keep game-specific behavior with the host. Changes to an export can affect generated artifacts, the author plugin, the runtime and existing packages. Trace the full path and keep public IDs, reflection names and versioned boundaries compatible or provide a migration.

## Set up and build

Use Python 3.12 and a native C++20 toolchain. Build ModTool from the repository root on the computer that runs the Editor.

| Host | Toolchain | Command |
| --- | --- | --- |
| Windows x64 | MSVC and Windows SDK | `.\UnrealPlugins\ModFramework\Tools\Build.bat` |
| Linux x64 | GNU C++ | `sh UnrealPlugins/ModFramework/Tools/Build.sh` |
| macOS x64 / ARM64 | AppleClang from Xcode or Command Line Tools | `sh UnrealPlugins/ModFramework/Tools/Build.sh` |

The build script uses the bundled CMake 4.4.5 CLI and the host C++20 toolchain to build `UnrealPlugins/ModFramework/Tools/build/ModTool/`. UHT reads libclang 21.1.8 and its shared resource headers directly from `UnrealPlugins/ModFramework/Tools/ThirdParty/libclang/`. Both dependencies are available offline.

Use `ModTool --help` to find a command group and `ModTool <group> --help` to list its public commands. Run `ModTool <group> <command> --help` for that command's named options. Command-line syntax errors return status 64. Diagnostics go to standard error so callers can read results from standard output.

TestSuite searches `../UnrealPlugins` through `AdditionalPluginDirectories` and builds ModFramework and ModExtensions_Distribution directly from the repository. Remove old generated copies of either plugin under `TestSuite/Plugins/` before building. Preserve local edits in a manual installation first. The small `TestSuiteUHT` project registers the same exporter with UE 5.6, whose build tool only discovers managed build plugins in its standard search locations.

Build TestSuite with the matching UE installation. This example is for Windows x64.

~~~powershell
$engine = "C:/Program Files/Epic Games/UE_5.6"
$project = (Resolve-Path "TestSuite/TestSuite.uproject").Path
$build = Join-Path $engine "Engine/Build/BatchFiles/Build.bat"
& $build TestSuiteEditor Win64 Development "-Project=$project" -Architecture=x64
& $build TestSuite Win64 Development "-Project=$project" -Architecture=x64
~~~

Use `Engine/Build/BatchFiles/Linux/Build.sh` for Linux x64 or `Engine/Build/BatchFiles/Mac/Build.sh` for Mac x64 or ARM64. Pass `TestSuiteEditor` or `TestSuite`, platform `Linux` or `Mac`, `Development`, `-Project=<absolute TestSuite.uproject>` and the matching `-Architecture=x64` or `-Architecture=arm64`. See [supported target tuples](Compatibility.md).

## Run TestSuite

Set `UMF_SDK` to the UE installation root containing `Engine/`. Windows can also discover the engine from the project's Engine association. Set `UMF_UBT_PLATFORM`, `UMF_UBT_ARCHITECTURE` and `UMF_CONFIGURATION` when selecting a build tuple other than the native Development default. Use the entry point for the target under test from the repository root.

~~~sh
python TestSuite/RunEditorTest.py
python TestSuite/RunGameTest.py
~~~

The scripts take zero arguments and prepare inputs required by the selected cases. Use the reported case ID and diagnostics to distinguish a failed assertion from discovery or prerequisite failures. Any of those produces a nonzero exit.

Mac and iOS select applicable `RegressionTests` and platform-specific cases only. Directories immediately under `TestScripts/` named `Apple/`, `Mac/` or `IOS/` restrict a case to both Apple targets, macOS or iOS respectively, including regressions. Use them only for behavior that requires that platform. Guard the corresponding Unreal Automation registrations for the same platforms.

### Prepare packaged Game fixtures

Game package cases run against a matching Cooked Game Stage and ModA, ModB and ModC packages. The release pin in `.github/test-mod-release.json` specifies the public `Nelaric/UMFCITestMod` fixture release. It supplies Windows and Linux Development Pak fixtures. For example, the command below checks the pinned manifest, target and digests and installs the Windows x64 fixture into a fresh directory. Use `linux-x64` for the Linux x64 fixture. The installer also recognizes `windows-arm64` and `linux-arm64` as fixture names. These are outside the current UMF Game target table.

~~~text
python -c "import json, sys; from pathlib import Path; sys.path.insert(0, str(Path('Scripts/CI').resolve())); from test_mod_release import install_release; install_release(json.loads(Path('.github/test-mod-release.json').read_text(encoding='utf-8')), 'windows-x64', Path('TestSuite/TestMods/Packages/Pak'))"
~~~

The default fixture root is `TestSuite/TestMods/Packages`. If it already contains a different fixture, install into a fresh parent and set `UMF_TEST_PACKAGING_ROOT` to that parent. Under `Pak/`, the runner expects `Hosts/<UBT-platform>/<architecture>/Stage/` and its sibling `AssetRegistry.bin`, plus `PrebuiltMods/` with the fixture archives and `Assets.json`. Keep source fixtures in `TestSuite/TestMods/Source/`. Use a matching staged game and the publisher's format and signing pipeline when producing a replacement fixture release.

### Add or update a case

Put the Python entry point in the test module's `Common/TestScripts/`, `Editor/TestScripts/` or `Game/TestScripts/` directory. `Common` runs in both targets. The case ID is derived from the module, classification and relative path. Put shared C++ and Python utilities in TestSuite's `Common` or `Infrastructure`. Assert the observable behavior and exact rejection reason where relevant. Python unit tests outside TestSuite use `unittest` and `test_*.py`. Adding a test framework requires maintainer approval.

### Verify WASM SDK changes

Build the host first, then generate the SDK for the matching Editor. Run relevant generation, package and host cases using that build's receipts. Review `Native/Include/SDK/Public/`, the published aliases and `ModWasmTypes.json`. Compile guest source with the packaged compiler. Exercise one WASM-only package and affected mixed packages in a matching Game. Rebuild stale fixtures with that SDK. Record compiler, Editor, Game, Cook, admission and teardown coverage separately.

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
- Use UE types for engine interfaces. Preserve released C ABI types, layout and ownership at existing binary boundaries. Across WASM use the versioned wire types, bounded buffers and opaque handles in [ModWasmProtocol.h](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModWASM/Public/ModWasmProtocol.h). Prefer typed constants and narrow interfaces. Justify new project macros and use Epic naming. Use clang-format for C++ and CSharpier for UE C#.

### Readability

Name values for their role and present business steps in execution order. Use named intermediate values when nested expressions would make readers reconstruct that order. Keep compatibility rules explicit and use language features where they make the intent easier to see.

### Public APIs, failures and Doxygen

Design ownership, calling and callback threads, scope and shutdown explicitly. Public asynchronous operations default to Game Thread callbacks. Give callers a cancellation handle, bounded work and one applicable terminal callback if supplied. State what cancellation means once work commits. Keep object lifetimes safe across asynchronous work and teardown. Return structured, stable errors for invalid external input, incompatibility and failed I/O. Assertions protect internal invariants. Report public API, package and ABI version changes and observable side effects.

Place consumer operations in the first `public:` section after the class opening and reflection macro. Put any framework integration and Unreal lifecycle methods in the next `public:` section without an intervening access specifier. Keep implementation details private or protected. Framework integration conventions do not grant authorization.

Document public declarations using the applicable contract and Doxygen rules. [Header file documentation standard](CodingStandards/HeaderDocumentation.md) · [Interface contracts and validation responsibility](CodingStandards/ValidationResponsibility.md) · [Source code commenting standard](#source-code-commenting-standard)

### Source code commenting standard

The [complete proposed standard](Development/SourceComments.md) covers L0–L5 documentation, mandatory contracts, semantic tags, ABI and concurrency examples, exceptions and review. Keep the authoritative contract on the declaration. Document non-obvious implementation reasons near the relevant code.

### Documentation conventions

- Start at [Docs](README.md). Keep task instructions in the guides, shared values in the reference and internal mechanisms in [Design](Design.md). State the owner, prerequisites, input, outcome and failure path for an operation.
- Pair English `.md` with Simplified Chinese `.zh-CN.md`. Preserve public identifiers, code and filenames. Prefer relative links in the same language. Keep examples conditional on actual game exports and label illustrative content.
- `Docs/API` and `Docs/CodingStandards` are Doxygen inputs. Link to other repository pages with absolute GitHub URLs in those inputs. Keep both SDK README files self-contained. Their only local links should work in the distributed plugin.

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

CI checks naming, formatting, Python code, workflow configuration, API documentation and native tools for pull requests targeting `main`. Configure **Settings → Actions → General → Require approval for all external contributors**. GitHub decides which runs require approval based on the PR author and the user who triggered the event. Repository and organization members can be exempt.

When a PR shows **Awaiting approval**, review the current changes in **Files changed**, including workflows, build scripts and tests. Open **Merge status** and click **Approve workflows to run**. GitHub holds the entire PR workflow until approval. Review new commits before approving their runs. Code review for merging remains separate.

Open the PR's **Checks** tab to see the three Editor and five Game jobs in the same **CI** run as Quality and Native Tools. This applies to internal, fork and Dependabot PRs. **CI Result** requires the full matrix for the current test merge. If `main` moves, update the PR branch to generate a new candidate.

**SDK Access** runs separately on `main` and supplies only encrypted SDK resources. Each platform requests its own files when its runner starts. The helper checks the current run, attempt, job and candidate, then encrypts the installer files and temporary download URLs to that job's public key. The client checks the issuer and digests and discards the private key before the build. A re-run creates fresh requests. If SDK setup fails, inspect **Receive SDK** on the affected job and the corresponding **SDK Access** run in Actions.

Restrict the `development-engine` environment to the `main` branch and keep `UMFCI_READ_TOKEN` there with read access to the private SDK repository. The helper must never execute PR code. Approved builds can read the installed SDK, so review how the changes use it and what they publish. Do not log signed URLs or upload the SDK, keys or decrypted manifests.

Record the tested engine, platform, configuration and results for a release. Use actual staged game and authoring SDK runs to qualify the target's package loading, World behavior and teardown. Test the selected backend and renderer on each published combination. Development CI's Development targets and the prebuilt Pak fixtures cover their own combinations.

## API documentation

Put Doxygen 1.18.0 on `PATH` and run the following from the repository root with Python 3.12. Open `.tools/api-docs/html/index.html`. The default build treats Doxygen warnings as errors. Regenerate from the exact commit or tag when consulting a different framework revision.

~~~sh
python Scripts/run_doxygen.py
~~~

API Pages uses publishing mode (`python Scripts/run_doxygen.py --publish`). GitHub Actions builds and deploys the reference from `main` pushes or manual workflow runs when `API_PAGES_ENABLED=true`. The project uses GitHub Actions as its Pages source. The organization site `Nelaric/nelaric.github.io` owns `docs.nelaric.com` and the project inherits its domain with its repository path. Leave the project's own custom domain unset.

For initial organization setup, publish the files in `Setup/OrganizationPages/` from the organization site repository's default branch root. Preserve unrelated routes on an existing site. Point the `docs` CNAME record to `nelaric.github.io` and enable HTTPS after domain validation. The framework's project root redirects to `API/`. [Published API](https://docs.nelaric.com/UnrealModFramework/API/)
