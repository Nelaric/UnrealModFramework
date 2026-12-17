<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Development.zh-CN.md)

# Framework development

Build the framework tools and TestSuite, run checks for the affected targets, and follow the project rules below. The framework targets UE 5.6.1 and later. Local development and Development CI use UE 5.6.1 as the baseline.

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

On Linux or Mac run the corresponding engine build script at `Engine/Build/BatchFiles/Linux/Build.sh` or `Engine/Build/BatchFiles/Mac/Build.sh`. Pass `TestSuiteEditor` or `TestSuite`, the platform, `Development`, `-Project=<absolute TestSuite.uproject>` and `-Architecture=x64` or `-Architecture=arm64`. Use platform `Linux` for Linux x64, `LinuxArm64` for Linux ARM64, and `Mac` for either Mac architecture.

## Run TestSuite

Set `UMF_SDK` to the UE installation root containing `Engine/`. Windows can also discover the engine from the project's Engine association. Set `UMF_UBT_PLATFORM`, `UMF_UBT_ARCHITECTURE` and `UMF_CONFIGURATION` when selecting a build tuple other than the native Development default. Use the entry point for the target under test from the repository root.

~~~sh
python TestSuite/RunEditorTest.py
python TestSuite/RunGameTest.py
~~~

The scripts take zero arguments and prepare inputs required by the selected cases. Use the reported case ID and diagnostics to distinguish a failed assertion from discovery or prerequisite failures. Any of those produces a nonzero exit.

Mac and iOS select applicable `RegressionTests` and platform-specific cases only. Directories immediately under `TestScripts/` named `Apple/`, `Mac/` or `IOS/` restrict a case to both Apple targets, macOS or iOS respectively, including regressions. Use them only for behavior that requires that platform. Guard the corresponding Unreal Automation registrations for the same platforms.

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

### Readability

Name values for their role and present business steps in execution order. Use named intermediate values when nested expressions would make readers reconstruct that order. Keep compatibility rules explicit and use language features where they make the intent easier to see.

### Public APIs, failures and Doxygen

Design ownership, calling and callback threads, scope and shutdown explicitly. Public asynchronous operations default to Game Thread callbacks. Give callers a cancellation handle, bounded work and one applicable terminal callback if supplied. State what cancellation means once work commits. Keep object lifetimes safe across asynchronous work and teardown. Return structured, stable errors for invalid external input, incompatibility and failed I/O. Assertions protect internal invariants. Report public API, package and ABI version changes and observable side effects.

Place consumer operations in the first `public:` section after the class opening and reflection macro. Put any framework integration and Unreal lifecycle methods in the next `public:` section without an intervening access specifier. Keep implementation details private or protected. Framework integration conventions do not grant authorization.

Document public declarations using the applicable contract and Doxygen rules. [Header file documentation standard](CodingStandards/HeaderDocumentation.md) · [Interface contracts and validation responsibility](CodingStandards/ValidationResponsibility.md) · [Source code commenting standard](#source-code-commenting-standard)

### Source code commenting standard

**Document status** Proposed draft

**Scope** Project-authored source code, public interfaces, executables, shared libraries, plugins and their technical documentation.

---

#### 1. Purpose and requirement levels

This standard reduces the cost of understanding, modifying, reviewing and collaborating on a large codebase. It helps developers understand responsibilities, interface contracts, design decisions and risks without reading the entire implementation, and reduces defects, compatibility breaks and security issues caused by wrong assumptions.

| Level | Meaning |
| --- | --- |
| MUST | Required. An exception requires a reason and approval from the responsible module maintainer. |
| SHOULD | Follow by default. A reasonable technical reason can justify an adjustment. |
| MAY | Use as needed. |

C and C++ headers follow the declaration coverage requirements in the header standard. Implementation files use comments as needed, with quality measured by accuracy, necessity, maintainability and usefulness to people who use or modify the code. [Header file documentation standard](CodingStandards/HeaderDocumentation.md)

#### 2. General principles

##### 2.1 Accuracy

Comments MUST accurately reflect actual behavior, a valid contract or clearly identified design intent. They must give readers a reliable account of the code.

##### 2.2 Informational value

Comments SHOULD prioritize information that readers need to make decisions about the code.

- Why (the reason for the implementation).
- Contract (the guarantees the interface provides).
- Constraints (conditions that are implicit in the code).
- Invariants (conditions that must always hold).
- Risks (possible consequences of changing the code).

Avoid repeating behavior the code already expresses clearly.

##### 2.3 Code first

Prefer to express behavior through clear names, sound abstractions, the type system, assertions, static checks or tests when they can do so directly.

Comments cannot replace necessary safety or security checks or tests.

##### 2.4 Maintain comments near the code

Comments MUST appear next to the code or declaration they describe.

Maintain design explanations shared by files or modules in a central location and reference them from the relevant code.

##### 2.5 Update documentation with the code

When a change makes an existing comment, interface document, architecture description or example obsolete, update or remove the affected material in the same change.

##### 2.6 Avoid redundancy

Remove obsolete, incorrect, duplicated or uninformative comments promptly.

Remove unused commented-out code.

#### 3. Language and format

- For an international open-source audience, use English in project-authored source comments, public API documentation and primary developer documentation. Quotations and localized documentation MAY use other languages.
- Follow the existing comment syntax, formatting and documentation generation conventions for the language and module.
- Use precise, concise and objective technical language, consistent terms and clear subjects.
- Avoid vague wording, unnecessary separators and decorative comments.
- Use single-line comments for short notes. Use multiline or documentation comments for complex contracts.
- Follow project limits on comment length. Links and commands MAY exceed them where the applicable format permits an exception.
- Keep keys, passwords, tokens, sensitive personal information and other confidential material out of comments.
- Use placeholders for secrets in examples.

#### 4. Documentation and comment levels

The project uses six levels of documentation and comments. The header standard defines the required coverage for C and C++ headers at L2–L4.

| Level | Subject | Requirement |
| --- | --- | --- |
| L0 | Project architecture | Describe executables, core libraries, plugins, processes and their relationships. Record key architecture decisions. |
| L1 | Subsystems and modules | For major modules, describe responsibilities, scope exclusions, entry points, dependencies, lifecycle and key constraints. |
| L2 | Source files | Document headers as required by the header standard. Explain an implementation file whose role is unclear or that involves a special platform, protocol or complex mechanism. Comment simple implementation files as needed. |
| L3 | Classes, interfaces and data structures | Document responsibilities and applicable contracts for public types, plugin SDK types and key internal abstractions. |
| L4 | Functions and methods | Document applicable contracts for public APIs, cross-boundary interfaces and internal functions with non-obvious behavior. |
| L5 | Local implementation | Explain complex algorithms, special handling and important constraints next to the implementation where the code cannot express them directly. |

##### 4.1 Architecture and module documentation (L0–L1)

Maintain a project architecture overview. Major subsystems MUST have discoverable module documentation, such as a `README.md` in the module directory. [Framework design](Design.md)

Module documentation covers the relevant topics.

- Responsibilities (what the module owns).
- Non-Responsibilities (what lies outside its scope).
- Entry Points (primary entry points).
- Dependencies (relationships and their direction).
- Data Flow (where data flows).
- Lifecycle (relevant stages and transitions).
- Threading Model (concurrency and thread requirements).
- Ownership (resource ownership).
- Invariants (conditions that must hold).
- Failure Handling (error handling and recovery).
- Related Documents (associated technical documentation).

Significant architecture decisions SHOULD have an architecture decision record (ADR) describing the context, decision, rationale and consequences.

Keep specifications shared across processes, languages, dynamic libraries or plugins in one authoritative document or interface declaration. Reference that source from other locations where the contract applies.

##### 4.2 File comments (L2)

Where a file header is needed, summarize its responsibility, important limits and relevant modules or design documents.

Follow the required Doxygen file header format for C and C++ headers. [Header file documentation standard](CodingStandards/HeaderDocumentation.md)

License declarations MUST follow the project's actual licensing and copyright policies. Use the actual applicable identifier where the project uses SPDX.

Preserve the license applicable to the file when adapting an example.

Maintain authorship and revision history outside ordinary file headers. Retain information required by law or license terms. [Copyright and file format](#copyright-and-file-format)

##### 4.3 Type, function and interface comments (L3–L4)

Public interface documentation MUST let callers understand observable behavior and correct usage without reading the implementation.

Place the documentation on the authoritative declaration visible to callers. Use implementation comments for implementation rationale and local constraints. Document consumer methods, Blueprint entry points, types, values and declarations used by consumers or derived types in English, on the declaration.

State each applicable contract. Details that types or the published contract already express fully can be left to those sources.

| Contract | Required information where applicable |
| --- | --- |
| Behavior and parameters | Behavior, input ranges, units, encoding, and the meaning of null and special values. |
| Results and errors | Return values, exceptions or error codes, partial success, state after failure and recovery. |
| Preconditions and postconditions | Conditions that callers must satisfy and guarantees after the call completes. |
| Ownership and lifetime | Allocation and release responsibilities, borrowing, validity and handle invalidation. |
| Concurrency and reentrancy | Thread safety, thread affinity, lock requirements, callback threads, blocking and reentrancy restrictions. |
| Side effects and state | External I/O, global state, events, resource consumption and state transitions. |
| Complexity and timing | Complexity, timeouts, cancellation, ordering or performance guarantees that materially affect callers. |
| Compatibility and security | API, ABI or protocol stability, deprecation and migration, trust boundaries and security preconditions. |

Use native or project-selected documentation tools and formats, such as Doxygen for C/C++ or PEP 257 docstrings for Python.

Use the header standard's required Doxygen forms and fields for C and C++ declaration documentation. [Header file documentation standard](CodingStandards/HeaderDocumentation.md)

Simple, unambiguous internal accessors defined only in implementation files can rely on their names.

##### 4.4 Local implementation comments (L5)

Record necessary non-obvious information next to the relevant implementation in these cases, including in inline and template bodies defined in headers.

- Key reasoning in complex algorithms.
- Special branches and edge cases.
- Synchronization mechanisms and lock order.
- Memory or resource safety reasoning.
- Platform compatibility handling.
- Temporary workarounds.
- Performance optimizations with a material impact.

For a long explanation, summarize it in the code and reference the fuller design document, test or benchmark.

#### 5. Additional requirements for cross-boundary and plugin interfaces

Multiple executables and independently released plugins have greater compatibility and lifecycle risks at their boundaries.

Authoritative interface documentation MUST cover the applicable information below.

| Boundary | Required information |
| --- | --- |
| Plugin lifecycle | Loading, initialization, operation, shutdown and unload order. Constraints involving active calls, callbacks and background tasks during unload. |
| API / ABI | Versions, stability commitments, calling conventions, data layout, extension rules and compatibility strategy. |
| Cross-module resources | Allocation and release responsibilities, release functions, handle validity, error propagation and exception handling within the owning module. |
| IPC / network protocols | Message formats, version negotiation, encoding, ordering, timeouts, retries, idempotency and unknown message handling. |
| CLI and configuration | Argument and configuration semantics, configuration defaults and precedence, exit codes, output conventions and migration. |
| Events and asynchronous work | Calling threads, event order, reentrancy, cancellation, completion notifications and failure handling. |
| Security boundaries | Input trust levels, permission requirements, validation location, isolation assumptions and safe failure behavior. |

Changes that affect these contracts MUST update the authoritative documentation and follow project compatibility rules for review, testing and any necessary migration or version management.

Compatibility and security guarantees require safeguards beyond comments.

#### 6. Semantic comment tags

Use consistent uppercase tags for important implementation constraints, temporary changes and technical debt.

Tags are project conventions. A language's documentation tool MAY treat them as ordinary comment text.

| Tag | Use |
| --- | --- |
| `NOTE:` | Non-obvious additional information. |
| `RATIONALE:` | Reasons and trade-offs behind a design decision. |
| `TODO:` | Specific work yet to be completed. |
| `FIXME:` | A known defect or incorrect behavior. |
| `HACK:` | A temporary implementation compromise. |
| `WORKAROUND:` | A measure that works around an external defect. |
| `WARNING:` | An important risk when calling or modifying code. |
| `INVARIANT:` | A condition that must remain true. |
| `SAFETY:` | Safety preconditions and reasoning about correctness. |
| `SECURITY:` | Security constraints and trust boundaries. |
| `LOCKING:` | Synchronization, lock coverage and lock order. |
| `LIFETIME:` | Object lifecycle and validity. |
| `OWNERSHIP:` | Resource ownership. |
| `PERF:` | A non-obvious performance design or reason for an optimization. |
| `COMPAT:` | A compatibility constraint. |
| `ABI:` | A binary interface restriction. |
| `DEPRECATED:` | Deprecation rationale and migration path. |
| `SEE:` | Related code, tests or design documentation. |

##### 6.1 Tag management

Choose a tag that matches the meaning and include the explanation.

Long-lived `TODO`, `FIXME`, `HACK` and `WORKAROUND` comments MUST reference a trackable issue or equivalent task record.

For a temporary workaround, describe the cause and removal condition. If the condition is unknown, record what needs confirmation.

Use `DEPRECATED` with the language's deprecation mechanism and describe the replacement interface or migration path when one exists.

Follow the project's security reporting and restricted tracking process for security issues.

##### 6.2 Tag format

~~~text
TAG: explanation

TAG(issue-reference): explanation
~~~

Issue numbers, documentation paths and other references MUST identify existing records.

Names and issue numbers in the following examples are placeholders.

#### 7. Comment examples

These examples use C/C++ syntax. Use the documentation and comment forms appropriate to other languages.

##### 7.1 Public plugin interface

~~~cpp
/**
 * @brief Creates a plugin instance for the current host.
 *
 * @return A new instance, or nullptr if initialization fails.
 * @pre The host runtime has been initialized.
 *
 * @par Ownership
 * The caller must release the instance using DestroyPlugin().
 *
 * @par Lifetime
 * Destroy the instance before unloading its defining module.
 *
 * @par Threading
 * Call only from the Game Thread.
 *
 * @par Failure
 * No instance is transferred to the caller on failure.
 */
PLUGIN_API PluginInstance* CreatePlugin();
~~~

##### 7.2 Concurrency constraints and rationale

~~~cpp
// LOCKING:
// Do not hold the registry mutex across plugin callbacks.
// Callbacks may re-enter the registry and deadlock.

InvokePluginCallback(Plugin);
~~~

##### 7.3 ABI layout

~~~cpp
// ABI:
// Check the v0 version and exact descriptor size before reading any fields after struct_size.

struct PluginDescriptor
{
	uint32_t abi_version;
	uint32_t struct_size;
	const char* name;
};
~~~

##### 7.4 Temporary workaround

~~~cpp
// WORKAROUND(#1234):
// Runtime 2.x may emit duplicate shutdown events.
// Remove when support for Runtime 2.x is dropped.

if (bShutdownStarted)
{
	return;
}
~~~

##### 7.5 Avoid repeating the code

**Redundant comment**

~~~cpp
// Check whether the plugin is null.
if (Plugin == nullptr)
{
	return Error::InvalidPlugin;
}
~~~

**Rationale to record when it reflects the design**

~~~cpp
// A plugin may become unavailable during shutdown.
// Report a recoverable error so the host can continue shutting down.

if (Plugin == nullptr)
{
	return Error::InvalidPlugin;
}
~~~

#### 8. Prohibitions and exceptions

##### 8.1 Prohibited comments

Exclude the following from submissions.

- Comments that are known to be wrong or that disagree with actual behavior.
- Redundant comments added just to increase comment coverage.
- Long-lived technical debt tags without context.
- Security or compatibility commitments that disagree with actual behavior.
- Comments that conceal unresolved security defects.
- Unverified claims about safety, security or thread safety used to bypass review.

##### 8.2 Third-party and generated code

Third-party dependencies and generated code are generally exempt from manual commenting requirements.

Preserve upstream source when the only purpose of an edit would be to meet this standard.

Maintain generated code documentation in the generator template, protocol definition or other source file that owns it.

Legal, license and upstream requirements take precedence.

#### 9. Code review and automated checks

##### 9.1 Code review

Authors MUST take responsibility for comments and documentation affected by new or changed code.

Reviewers MUST check the relevant items based on the impact of the change. [Local checks](#run-the-local-checks)

- [ ] Do new or changed public interfaces have accurate, complete documentation of their applicable contracts?
- [ ] Do new or changed C and C++ headers and declarations meet the header standard's applicable documentation requirements?
- [ ] Are important threading, lifetime, security and compatibility constraints explicit and verifiable?
- [ ] Do the comments, code, tests, examples and related architecture documents agree?
- [ ] Are debt and workarounds traceable, with clear removal conditions or items to confirm?
- [ ] Are there obsolete, duplicated or misleading comments, or information that should stay private?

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
