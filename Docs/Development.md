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

Document public declarations using the contract and Doxygen rules below. [Source code commenting standard](#source-code-commenting-standard)

### Source code commenting standard

This standard applies to project-authored source, public interfaces and technical documentation for the framework, executable tools, shared libraries and plugins. Record the information readers need to understand a module or use and change an interface safely.

| Level | Meaning |
| --- | --- |
| `MUST` | Required. An exception requires a reason and approval from the maintainer responsible for the module under the project exception rules. |
| `SHOULD` | The default practice. A concrete technical reason can justify a different approach. |
| `MAY` | Optional where useful. |

#### Writing and maintenance

- Comments MUST describe actual behavior, an applicable contract or clearly identified design intent. Explain the reasons, guarantees, constraints, invariants and risks that matter to callers or maintainers.
- Prefer clear names, types and abstractions to express behavior directly. Use assertions, static checks and tests to enforce requirements where appropriate. Judge comments by their accuracy, necessity, maintainability and usefulness to the reader. Let the contract determine the number of comments and the level of detail.
- Comments MUST be placed next to the declaration or implementation they describe. Maintain shared specifications in one authoritative document or declaration and link to it from other affected files and modules.
- When a change invalidates a comment, interface document, design note or example, update or remove it in the same change. Remove stale, redundant and misleading comments and unused commented-out code. Support claims about thread safety, security and compatibility with verifiable behavior.
- Use English for project-authored source comments and docstrings, public API documentation and primary developer documentation. Quotations and localized documents MAY retain other languages. Use precise terms consistently and follow the language, module and documentation tool's syntax and formatting. Place long commands or links in a linked document when the source format has a line limit.
- Keep credentials, personal data and other confidential material out of comments and examples. Use placeholders for sensitive values.

#### Documentation levels

| Level | Location | Requirement |
| --- | --- | --- |
| L0 | Project architecture | Maintain an overview of executables, core libraries, plugins, processes and their relationships. Include component dependencies, lifecycle and trust boundaries. [Framework design](Design.md) |
| L1 | Subsystem or module | Maintain discoverable documentation for each major subsystem, module, shared library and standalone tool. A `README.md` in the owning directory is the preferred location. Record responsibilities and scope limits, entry points, dependencies and their direction, supported targets and lifecycle. Where relevant, explain data flow, threading, ownership, invariants, failures and recovery. |
| L2 | Source file | Explain the purpose of files whose role, platform constraints, protocol or mechanism are hard to infer. Include relevant limits and references. Simple files MAY use a short note where helpful. Public C++ headers follow the `@file` rule below. |
| L3 | Type or interface | Document the responsibilities and applicable contracts of public or cross-module types, structures and values, SDK types and internal abstractions that carry an important contract. |
| L4 | Function or method | Document the applicable contract of public, Blueprint, SDK and other cross-boundary entry points, declarations used by consumers or derived types, and internal functions with non-obvious behavior. |
| L5 | Local implementation | Document non-obvious algorithmic reasoning, edge cases, synchronization and lock order, memory and resource safety, platform handling, workarounds and significant optimizations next to the affected code. Summarize long explanations and link to the relevant design, test or benchmark. |

Significant architecture decisions SHOULD have an architecture decision record (ADR) with the context, decision, alternatives, rationale and consequences. Link to the record from affected modules. Use Git for authorship and version history. Preserve required copyright and license notices. Where an SPDX identifier is used, it MUST match the license applicable to that file. [Copyright and file format](#copyright-and-file-format)

#### Declaration contracts

Record a public contract on the authoritative declaration visible to callers. At the implementation, document local constraints and the reasons for implementation choices. Where names, types or an existing public contract fully express a detail, they can carry that information. Use the documentation form supported by the language and project, such as Doxygen for C++ and PEP 257 docstrings for Python.

| Contract | Required information where applicable |
| --- | --- |
| Behavior and inputs | Observable behavior, input ranges, units, encoding, nullability and special values. |
| Results and errors | Return values, error codes or supported exceptions, partial success, state after failure and recovery. |
| Preconditions and postconditions | Conditions callers must meet and guarantees after the operation completes. |
| Ownership and lifetime | Allocation and release responsibilities, borrowing, validity and handle invalidation. |
| Concurrency and reentrancy | Thread safety, allowed calling and callback threads, lock requirements, blocking and reentrancy. |
| Side effects and state | External I/O, shared state, emitted events, resource consumption and state transitions. |
| Cost and timing | Material complexity or performance guarantees, timeouts, cancellation and ordering. |
| Compatibility and security | API, ABI or protocol stability, deprecation and migration, trust boundaries and prerequisites for safe calls. |

#### C++ and Doxygen format

- Put Doxygen `@file` immediately after the copyright notice in public headers. Use `///` for a one-line declaration comment and a tagged `/** ... */` block for multiple lines. Keep comment content lines to at most 75 characters and start each block paragraph with an `@` tag.
- Use `///<` for short comments after values or fields. Keep the content to at most 25 characters and align these comments within an enum. When an enum value needs a longer explanation, use leading comments for all its values.
- Use tags such as `@param`, `@return`, `@pre`, `@post`, `@note`, `@warning`, `@see` and `@deprecated` for the relevant parts of the contract. Use `@par` for named sections such as ownership, lifetime and threading.

#### Framework boundaries

Document these requirements where they apply at boundaries between modules, processes, languages, dynamic libraries or independently released components.

| Boundary | Required information where applicable |
| --- | --- |
| Mod and World lifecycle | Order of admission, loading, initialization, readiness, shutdown and unload. Lifetime of handles and scopes, and constraints on active calls, callbacks and background work during teardown. |
| Public API and released C ABI | Version and stability guarantees, calling convention, layout, extension rules and compatibility policy. |
| Cross-module resources | Which side allocates and releases resources, release entry points, handle validity, and how errors and exceptions are handled at the boundary. |
| Interprocess and network protocols | Message format, encoding, version negotiation, ordering, timeouts, retries, idempotency and handling of unknown messages. |
| ModxxxTool CLI and configuration | Arguments and configuration semantics, applicable defaults and precedence, exit codes, stdout and stderr, output formats consumed by other tools, and migration. |
| Hooks, Events, Blueprint and asynchronous work | Calling and callback threads, dispatch order, reentrancy, cancellation, continuation, completion and failure behavior. |
| Security | Input trust assumptions, required grants, validation location, isolation assumptions and safe failure behavior. |

A change to a boundary contract MUST update its authoritative documentation. Follow the project's compatibility, review and verification rules, including migration or versioning where required. For operations that can fail after work begins, state what may have committed, what is rolled back and whether retry is safe.

#### Semantic comment tags

Use an uppercase project tag in an implementation comment when it helps readers locate a constraint, temporary change or item of technical debt. Give the reason or action after the tag.

| Tag | Use |
| --- | --- |
| `NOTE` | Important context that the code does not convey. |
| `RATIONALE` | Reasons for a decision or trade-off. |
| `TODO` | Specific deferred work. |
| `FIXME` | A known defect or incorrect behavior. |
| `HACK` | A temporary compromise in the implementation. |
| `WORKAROUND` | A temporary measure for an external defect. |
| `WARNING` | A material risk when calling or changing code. |
| `INVARIANT` | A condition that must hold. |
| `SAFETY` | Preconditions or reasoning for memory, type or resource safety. |
| `SECURITY` | A security constraint or trust boundary. |
| `LOCKING` | Synchronization, lock coverage or lock order. |
| `LIFETIME` | Object or reference validity. |
| `OWNERSHIP` | Resource ownership and release obligations. |
| `PERF` | A non-obvious performance decision or optimization. |
| `COMPAT` | A compatibility constraint. |
| `ABI` | A binary interface constraint. |
| `DEPRECATED` | A reason for deprecation and a migration path. |
| `SEE` | A reference to related code, a test or a design document. |

~~~text
TAG: explanation
TAG(issue-reference): explanation
~~~

Long-lived `TODO`, `FIXME`, `HACK` and `WORKAROUND` comments MUST reference a trackable issue or equivalent task. References MUST resolve to an existing record. For a temporary workaround, document the cause and removal condition, or record what needs to be confirmed. Use `DEPRECATED` with the language's deprecation mechanism and give an alternative or migration path where available. Follow the project's security reporting process where designated. Track vulnerability details in a restricted channel.

#### Examples

Example identifiers and issue numbers are placeholders.

**Public plugin interface**

~~~cpp
/** @brief Creates a plugin instance for the current host.
 * @pre The host runtime has been initialized.
 * @return A new instance, or nullptr if initialization fails.
 * @post The host cleans up partial initialization on failure.
 *
 * @par Ownership
 * Release the returned instance through DestroyPlugin().
 *
 * @par Lifetime
 * Destroy the instance before unloading its defining module.
 *
 * @par Threading
 * Call on the Game Thread.
 */
EXAMPLE_PLUGIN_API FExamplePluginInstance* CreatePlugin();
~~~

**Locking and reentrancy**

~~~cpp
// LOCKING: Release the registry lock before invoking callbacks.
// A callback may re-enter the registry and acquire the same lock.
InvokePluginCallback(Plugin);
~~~

**ABI compatibility**

~~~cpp
// ABI: Preserve existing field offsets for ABI v1 clients.
// Follow the published size negotiation rules when adding fields.
struct FExamplePluginDescriptor
{
	uint32_t AbiVersion;
	uint32_t StructSize;
	const char* Name;
};
~~~

**Temporary workaround**

~~~cpp
// WORKAROUND(#1234): Runtime 2.x may emit duplicate shutdown events.
// Remove after support for Runtime 2.x ends.
if (bShutdownStarted)
{
	return;
}
~~~

**Rationale for a failure path**

~~~cpp
// RATIONALE: A plugin may disappear during shutdown. Report a
// recoverable error so the host can finish shutting down.
if (Plugin == nullptr)
{
	return EExampleError::InvalidPlugin;
}
~~~

#### Third-party and generated code

Apply manual commenting requirements to project-authored source. Preserve upstream files and applicable legal, license and upstream requirements. Maintain generated documentation in the generator templates, protocol definitions or other source inputs that own the contract.

#### Review and automated checks

Authors and reviewers are responsible for the comments and documentation affected by a change. Use the existing checks for public API coverage and Doxygen format. Reviewers MUST evaluate semantics in the context of the change. [Local checks](#run-the-local-checks)

- [ ] New or changed public declarations state the applicable contracts accurately and completely.
- [ ] Material threading, lifetime, security and compatibility guarantees are clear and verifiable.
- [ ] Comments, implementation, tests, examples and related design documents agree.
- [ ] Long-lived debt and workarounds are traceable. Workarounds state a removal condition or what still needs confirmation.
- [ ] Comments add relevant, current information and omit confidential material.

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
