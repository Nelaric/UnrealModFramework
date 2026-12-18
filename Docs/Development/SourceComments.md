<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](SourceComments.zh-CN.md)

# Source code commenting standard

[Development](../Development.md) · [Header documentation](../CodingStandards/HeaderDocumentation.md) · [Validation](../CodingStandards/ValidationResponsibility.md)

**Document status** Proposed draft

**Scope** Project-authored source code, public interfaces, executables, shared libraries, plugins and their technical documentation.

---

## 1. Purpose and requirement levels

Good comments cut down the time spent reading, modifying, and reviewing a large codebase. They let developers understand module responsibilities, interface contracts, design trade-offs, and risks without reading every implementation file—and prevent bugs, compatibility breaks, and security issues caused by wrong assumptions.

| Level | Meaning |
| --- | --- |
| MUST | Mandatory. Exceptions need a documented reason and approval from the module maintainer. |
| SHOULD | Default rule; deviate only with a solid technical reason. |
| MAY | Optional. |

C and C++ headers follow the declaration coverage rules in the [Header file documentation standard](../CodingStandards/HeaderDocumentation.md). Implementation files are commented as needed, judged on accuracy, necessity, maintainability, and usefulness to anyone reading or modifying the code.

## 2. General principles

### 2.1 Accuracy

Comments MUST accurately reflect real behavior, active contracts, or explicit design intent so readers can trust what they read.

### 2.2 Informational value

Comments SHOULD focus on information that isn't obvious from reading the code alone:

- **Why** — why this approach was chosen.
- **Contract** — what guarantees the interface makes.
- **Constraints** — implicit conditions callers or maintainers must respect.
- **Invariants** — conditions that always hold.
- **Risks** — what can break if the code changes.

Don't restate what the code already says clearly.

### 2.3 Code first

Whenever clear naming, clean abstractions, the type system, assertions, static checks, or tests can express a requirement directly, prefer them over comments. Comments never substitute for real safety checks, security validation, or tests.

### 2.4 Maintain comments near the code

Keep comments right next to the code or declaration they describe. Put design explanations shared across files or modules in one central document and link to it from the code.

### 2.5 Update documentation with the code

If a change invalidates an existing comment, interface doc, architecture note, or example, update or remove it in the same change.

### 2.6 Avoid redundancy

Clean up stale, wrong, duplicate, or low-value comments promptly, and delete dead commented-out code.

## 3. Language and format

- Write project-authored source comments, public API docs, and primary developer docs in English for an international audience (quotations and localized docs MAY use other languages).
- Follow each language and module's existing comment syntax, formatting, and doc-generation style.
- Keep technical writing concrete, concise, and consistent, with clear subjects and terminology; skip vague wording, filler dividers, and decorative banners.
- Use single-line comments for brief notes and block/doc comments for detailed contracts.
- Respect project line-length rules (links and commands MAY exceed them where allowed by the formatter).
- Never put keys, passwords, tokens, personal data, or other secrets in comments; always use placeholders in examples.

## 4. Documentation and comment levels

The project organizes documentation across six levels, with the header standard defining required C/C++ header coverage for L2–L4.

| Level | Subject | Requirement |
| --- | --- | --- |
| L0 | Project architecture | Describe executables, core libraries, plugins, processes, how they fit together, and major architecture decisions. |
| L1 | Subsystems and modules | For major modules, cover responsibilities, non-goals, entry points, dependencies, lifecycle, and main constraints. |
| L2 | Source files | Document headers per the header standard. Add file-level notes to implementation files whose role isn't obvious or that deal with special platforms, protocols, or tricky mechanisms; comment straightforward `.cpp` files only as needed. |
| L3 | Classes, interfaces, and data structures | Document responsibilities and contracts for public types, plugin SDK types, and major internal abstractions. |
| L4 | Functions and methods | Document contracts for public APIs, cross-boundary interfaces, and internal functions with non-obvious behavior. |
| L5 | Local implementation | Explain tricky algorithms, special cases, and hidden constraints inline whenever the code can't speak for itself. |

### 4.1 Architecture and module documentation (L0–L1)

Keep a top-level architecture overview ([Framework design](../Design.md)), and give major subsystems discoverable module docs such as a local `README.md`. Cover whichever topics apply:

- **Responsibilities** — what the module owns.
- **Non-Responsibilities** — what is out of scope.
- **Entry Points** — main entry points.
- **Dependencies** — what it depends on and in which direction.
- **Data Flow** — how data moves through it.
- **Lifecycle** — stages and transitions.
- **Threading Model** — concurrency and thread affinity.
- **Ownership** — who owns which resources.
- **Invariants** — conditions that must always hold.
- **Failure Handling** — error reporting and recovery.
- **Related Documents** — linked specs or design notes.

Significant architecture decisions SHOULD have an architecture decision record (ADR) covering context, decision, rationale, and consequences.

Keep specs shared across processes, languages, dynamic libraries, or plugins in a single authoritative doc or interface header, and point to it from everywhere else instead of duplicating the contract.

### 4.2 File comments (L2)

When a file needs a header comment, briefly summarize its role, key limits, and related modules or design docs. C and C++ headers follow the Doxygen file header format in the [Header file documentation standard](../CodingStandards/HeaderDocumentation.md).

License headers MUST follow the project's actual copyright and licensing rules (using the real SPDX identifier where applicable, and preserving the file's actual license when adapting examples). Don't maintain author lists or revision logs inside regular file headers—leave only what law or license terms require. See [Copyright and file format](../Development.md#copyright-and-file-format).

### 4.3 Type, function and interface comments (L3–L4)

Public interface docs MUST give callers enough to understand observable behavior and correct usage without reading the implementation.

Put contract documentation on the authoritative declaration callers see, reserving implementation comments for internal rationale and local constraints. Write English declaration docs for consumer methods, Blueprint entry points, types, values, and anything callers or subclasses rely on.

Cover every applicable row below, skipping anything already stated unambiguously by the types or published contract:

| Contract | Required information where applicable |
| --- | --- |
| Behavior and parameters | What it does, valid ranges, units, encoding, and meaning of null or special values. |
| Results and errors | Return values, exceptions or error codes, partial success, post-failure state, and recovery. |
| Preconditions and postconditions | What callers must guarantee beforehand and what holds once the call finishes. |
| Ownership and lifetime | Allocation/release responsibility, borrowing rules, validity, and handle invalidation. |
| Concurrency and reentrancy | Thread safety, thread affinity, locking rules, callback threads, blocking, and reentrancy limits. |
| Side effects and state | External I/O, global state, events, resource usage, and state transitions. |
| Complexity and timing | Algorithmic cost, timeouts, cancellation, ordering, or performance guarantees that matter to callers. |
| Compatibility and security | API/ABI/protocol stability, deprecation and migration, trust boundaries, and security preconditions. |

Use the project's standard doc format for each language (Doxygen for C/C++, PEP 257 docstrings for Python), following the required Doxygen forms in the [Header file documentation standard](../CodingStandards/HeaderDocumentation.md). Trivial, self-explanatory internal accessors defined solely in `.cpp` files don't need comments.

### 4.4 Local implementation comments (L5)

Add brief inline notes next to non-obvious implementation code (including inline and template definitions in headers) when dealing with:

- Non-trivial reasoning in complex algorithms.
- Special branches and edge cases.
- Synchronization rules and lock ordering.
- Memory or resource safety assumptions.
- Platform-specific quirks.
- Temporary workarounds.
- Performance optimizations with real impact.

If an explanation gets long, summarize the gist inline and link to the design doc, test, or benchmark.

## 5. Additional requirements for cross-boundary and plugin interfaces

Boundaries between separate executables and independently released plugins carry much higher compatibility and lifetime risk, so authoritative interface docs MUST cover whichever areas apply:

| Boundary | Required information |
| --- | --- |
| Plugin lifecycle | Load, init, run, stop, and unload ordering, plus rules for in-flight calls, callbacks, and background work during unload. |
| API / ABI | Versions, stability guarantees, calling conventions, data layout, extension rules, and compatibility policy. |
| Cross-module resources | Who allocates and frees, release functions, handle lifetimes, error propagation, and exception handling inside the owning module. |
| IPC / network protocols | Message formats, version negotiation, encoding, ordering, timeouts, retries, idempotency, and unknown-message handling. |
| CLI and configuration | Flags, config keys, defaults and precedence, exit codes, output format, and migration. |
| Events and asynchronous work | Calling threads, event ordering, reentrancy, cancellation, completion callbacks, and failure handling. |
| Security boundaries | Input trust levels, required permissions, validation points, isolation assumptions, and fail-safe behavior. |

Any change affecting these contracts MUST update the authoritative docs and follow project rules for review, testing, versioning, and migration. Comments alone never guarantee compatibility or security.

## 6. Semantic comment tags

Use consistent uppercase tags to call out important constraints, workarounds, and technical debt. These are project conventions; doc generators MAY treat them as plain text.

| Tag | Use |
| --- | --- |
| `NOTE:` | Non-obvious context worth knowing. |
| `RATIONALE:` | Why a design choice or trade-off was made. |
| `TODO:` | Concrete remaining work. |
| `FIXME:` | Known bug or broken behavior. |
| `HACK:` | Temporary compromise in the implementation. |
| `WORKAROUND:` | Code working around an external bug. |
| `WARNING:` | Real hazard when calling or changing this code. |
| `INVARIANT:` | Condition that must always remain true. |
| `SAFETY:` | Safety preconditions and correctness reasoning. |
| `SECURITY:` | Security constraint or trust boundary. |
| `LOCKING:` | Synchronization rules, lock coverage, and lock order. |
| `LIFETIME:` | Object lifetime and validity rules. |
| `OWNERSHIP:` | Resource ownership rules. |
| `PERF:` | Non-obvious performance constraint or optimization reason. |
| `COMPAT:` | Compatibility constraint. |
| `ABI:` | Binary interface restriction. |
| `DEPRECATED:` | Why something is deprecated and how to migrate. |
| `SEE:` | Pointer to related code, tests, or design docs. |

### 6.1 Tag management

Pick the tag that matches the situation and explain it clearly:

- Long-lived `TODO`, `FIXME`, `HACK`, and `WORKAROUND` comments MUST reference a tracked issue or equivalent task ID.
- Workarounds must state what caused them and when they can be removed (or what still needs confirming if the removal condition isn't known yet).
- Pair `DEPRECATED` with the language's deprecation attribute and point to the replacement or migration path if one exists.
- Report and track security bugs through the project's restricted security process rather than public comments.

### 6.2 Tag format

~~~text
TAG: explanation

TAG(issue-reference): explanation
~~~

Issue numbers, file paths, and other references MUST point to real records (names and numbers in the examples below are placeholders).

## 7. Comment examples

These examples use C/C++ syntax. Use the documentation and comment forms appropriate to other languages.

### 7.1 Public plugin interface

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

### 7.2 Concurrency constraints and rationale

~~~cpp
// LOCKING:
// Do not hold the registry mutex across plugin callbacks.
// Callbacks may re-enter the registry and deadlock.

InvokePluginCallback(Plugin);
~~~

### 7.3 ABI layout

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

### 7.4 Temporary workaround

~~~cpp
// WORKAROUND(#1234):
// Runtime 2.x may emit duplicate shutdown events.
// Remove when support for Runtime 2.x is dropped.

if (bShutdownStarted)
{
	return;
}
~~~

### 7.5 Avoid repeating the code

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

## 8. Prohibitions and exceptions

### 8.1 Prohibited comments

Keep the following out of submissions:

- Comments known to be wrong or out of sync with actual behavior.
- Boilerplate comments added only to pad comment coverage.
- Long-lived tech-debt tags with no context.
- Security or compatibility claims that don't match what the code actually does.
- Comments that gloss over unresolved security bugs.
- Unverified safety, security, or thread-safety claims used to wave off review.

### 8.2 Third-party and generated code

Third-party code and generated files are generally exempt from manual commenting rules. Don't modify upstream source solely to satisfy this standard—keep generated-code docs in the template, protocol definition, or source that produces them. Legal, license, and upstream terms always take precedence.

## 9. Code review and automated checks

### 9.1 Code review

Authors MUST keep comments and docs in sync with any code they add or change, and reviewers MUST verify the applicable items below based on scope (see [Local checks](../Development.md#run-the-local-checks)):

- [ ] Do new or changed public interfaces accurately document all applicable contracts?
- [ ] Do new or changed C/C++ headers and declarations satisfy the header documentation standard?
- [ ] Are key threading, lifetime, security, and compatibility constraints clear and verifiable?
- [ ] Do comments, code, tests, examples, and architecture docs all agree?
- [ ] Are tech debt and workarounds tracked, with clear removal conditions or open questions?
- [ ] Are stale, duplicate, misleading, or sensitive comments removed?
