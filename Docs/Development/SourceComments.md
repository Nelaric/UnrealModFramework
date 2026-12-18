<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](SourceComments.zh-CN.md)

# Source code commenting standard

[Development](../Development.md) · [Header documentation](../CodingStandards/HeaderDocumentation.md) · [Validation](../CodingStandards/ValidationResponsibility.md)

**Document status** Proposed draft

**Scope** Project-authored source code, public interfaces, executables, shared libraries, plugins and their technical documentation.

---

## 1. Purpose and requirement levels

This standard reduces the cost of understanding, modifying, reviewing and collaborating on a large codebase. It helps developers understand responsibilities, interface contracts, design decisions and risks without reading the entire implementation, and reduces defects, compatibility breaks and security issues caused by wrong assumptions.

| Level | Meaning |
| --- | --- |
| MUST | Required. An exception requires a reason and approval from the responsible module maintainer. |
| SHOULD | Follow by default. A reasonable technical reason can justify an adjustment. |
| MAY | Use as needed. |

C and C++ headers follow the declaration coverage requirements in the header standard. Implementation files use comments as needed, with quality measured by accuracy, necessity, maintainability and usefulness to people who use or modify the code. [Header file documentation standard](../CodingStandards/HeaderDocumentation.md)

## 2. General principles

### 2.1 Accuracy

Comments MUST accurately reflect actual behavior, a valid contract or clearly identified design intent. They must give readers a reliable account of the code.

### 2.2 Informational value

Comments SHOULD prioritize information that readers need to make decisions about the code.

- Why (the reason for the implementation).
- Contract (the guarantees the interface provides).
- Constraints (conditions that are implicit in the code).
- Invariants (conditions that must always hold).
- Risks (possible consequences of changing the code).

Avoid repeating behavior the code already expresses clearly.

### 2.3 Code first

Prefer to express behavior through clear names, sound abstractions, the type system, assertions, static checks or tests when they can do so directly.

Comments cannot replace necessary safety or security checks or tests.

### 2.4 Maintain comments near the code

Comments MUST appear next to the code or declaration they describe.

Maintain design explanations shared by files or modules in a central location and reference them from the relevant code.

### 2.5 Update documentation with the code

When a change makes an existing comment, interface document, architecture description or example obsolete, update or remove the affected material in the same change.

### 2.6 Avoid redundancy

Remove obsolete, incorrect, duplicated or uninformative comments promptly.

Remove unused commented-out code.

## 3. Language and format

- For an international open-source audience, use English in project-authored source comments, public API documentation and primary developer documentation. Quotations and localized documentation MAY use other languages.
- Follow the existing comment syntax, formatting and documentation generation conventions for the language and module.
- Use precise, concise and objective technical language, consistent terms and clear subjects.
- Avoid vague wording, unnecessary separators and decorative comments.
- Use single-line comments for short notes. Use multiline or documentation comments for complex contracts.
- Follow project limits on comment length. Links and commands MAY exceed them where the applicable format permits an exception.
- Keep keys, passwords, tokens, sensitive personal information and other confidential material out of comments.
- Use placeholders for secrets in examples.

## 4. Documentation and comment levels

The project uses six levels of documentation and comments. The header standard defines the required coverage for C and C++ headers at L2–L4.

| Level | Subject | Requirement |
| --- | --- | --- |
| L0 | Project architecture | Describe executables, core libraries, plugins, processes and their relationships. Record key architecture decisions. |
| L1 | Subsystems and modules | For major modules, describe responsibilities, scope exclusions, entry points, dependencies, lifecycle and key constraints. |
| L2 | Source files | Document headers as required by the header standard. Explain an implementation file whose role is unclear or that involves a special platform, protocol or complex mechanism. Comment simple implementation files as needed. |
| L3 | Classes, interfaces and data structures | Document responsibilities and applicable contracts for public types, plugin SDK types and key internal abstractions. |
| L4 | Functions and methods | Document applicable contracts for public APIs, cross-boundary interfaces and internal functions with non-obvious behavior. |
| L5 | Local implementation | Explain complex algorithms, special handling and important constraints next to the implementation where the code cannot express them directly. |

### 4.1 Architecture and module documentation (L0–L1)

Maintain a project architecture overview. Major subsystems MUST have discoverable module documentation, such as a `README.md` in the module directory. [Framework design](../Design.md)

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

### 4.2 File comments (L2)

Where a file header is needed, summarize its responsibility, important limits and relevant modules or design documents.

Follow the required Doxygen file header format for C and C++ headers. [Header file documentation standard](../CodingStandards/HeaderDocumentation.md)

License declarations MUST follow the project's actual licensing and copyright policies. Use the actual applicable identifier where the project uses SPDX.

Preserve the license applicable to the file when adapting an example.

Maintain authorship and revision history outside ordinary file headers. Retain information required by law or license terms. [Copyright and file format](../Development.md#copyright-and-file-format)

### 4.3 Type, function and interface comments (L3–L4)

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

Use the header standard's required Doxygen forms and fields for C and C++ declaration documentation. [Header file documentation standard](../CodingStandards/HeaderDocumentation.md)

Simple, unambiguous internal accessors defined only in implementation files can rely on their names.

### 4.4 Local implementation comments (L5)

Record necessary non-obvious information next to the relevant implementation in these cases, including in inline and template bodies defined in headers.

- Key reasoning in complex algorithms.
- Special branches and edge cases.
- Synchronization mechanisms and lock order.
- Memory or resource safety reasoning.
- Platform compatibility handling.
- Temporary workarounds.
- Performance optimizations with a material impact.

For a long explanation, summarize it in the code and reference the fuller design document, test or benchmark.

## 5. Additional requirements for cross-boundary and plugin interfaces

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

## 6. Semantic comment tags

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

### 6.1 Tag management

Choose a tag that matches the meaning and include the explanation.

Long-lived `TODO`, `FIXME`, `HACK` and `WORKAROUND` comments MUST reference a trackable issue or equivalent task record.

For a temporary workaround, describe the cause and removal condition. If the condition is unknown, record what needs confirmation.

Use `DEPRECATED` with the language's deprecation mechanism and describe the replacement interface or migration path when one exists.

Follow the project's security reporting and restricted tracking process for security issues.

### 6.2 Tag format

~~~text
TAG: explanation

TAG(issue-reference): explanation
~~~

Issue numbers, documentation paths and other references MUST identify existing records.

Names and issue numbers in the following examples are placeholders.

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

Exclude the following from submissions.

- Comments that are known to be wrong or that disagree with actual behavior.
- Redundant comments added just to increase comment coverage.
- Long-lived technical debt tags without context.
- Security or compatibility commitments that disagree with actual behavior.
- Comments that conceal unresolved security defects.
- Unverified claims about safety, security or thread safety used to bypass review.

### 8.2 Third-party and generated code

Third-party dependencies and generated code are generally exempt from manual commenting requirements.

Preserve upstream source when the only purpose of an edit would be to meet this standard.

Maintain generated code documentation in the generator template, protocol definition or other source file that owns it.

Legal, license and upstream requirements take precedence.

## 9. Code review and automated checks

### 9.1 Code review

Authors MUST take responsibility for comments and documentation affected by new or changed code.

Reviewers MUST check the relevant items based on the impact of the change. [Local checks](../Development.md#run-the-local-checks)

- [ ] Do new or changed public interfaces have accurate, complete documentation of their applicable contracts?
- [ ] Do new or changed C and C++ headers and declarations meet the header standard's applicable documentation requirements?
- [ ] Are important threading, lifetime, security and compatibility constraints explicit and verifiable?
- [ ] Do the comments, code, tests, examples and related architecture documents agree?
- [ ] Are debt and workarounds traceable, with clear removal conditions or items to confirm?
- [ ] Are there obsolete, duplicated or misleading comments, or information that should stay private?
