<!-- Copyright (c) 2026 Nelaric Contributors -->

# Header file documentation standard

**Document status** Proposed draft

**Scope** Project-authored C and C++ headers, including `.h`, `.hpp`, `.hh` and `.hxx`.

Headers are the authoritative interface documentation. A developer must be able to use an interface correctly by reading the header and the contracts it references. Document the contract on its authoritative declaration. For inline and template bodies in a header, explain non-obvious implementation decisions near the relevant code.

This standard supplements the general rules for language, accuracy, proximity and maintenance. Implementation files follow the general standard and document necessary rationale, invariants and constraints as needed. [Source code commenting standard](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Development.md#source-code-commenting-standard) · [简体中文](HeaderDocumentation.zh-CN.md)

## 1. Required declarations

| Declaration | Requirement | Minimum information |
| --- | --- | --- |
| Header file | MUST | File responsibility and owning module |
| Namespace | MUST on the first authoritative declaration | Responsibility and scope |
| Class | MUST | Responsibility and applicable contracts |
| Struct | MUST | Purpose and data constraints |
| Union | MUST | Purpose, active members and access constraints |
| Enum | MUST | Purpose of the enumeration |
| Enumerator | MUST | Meaning of each value |
| Concept | MUST | Constraints and semantic requirements |
| Type alias | MUST | Purpose and meaning of the alias |
| Public member function | MUST | Complete calling contract |
| Protected member function | MUST | Behavior and constraints on derived types |
| Private member function | MUST | Behavior and applicable internal constraints |
| Free function | MUST | Complete calling contract |
| Constructor | MUST | Initialization and preconditions |
| Destructor | MUST | Resource release and lifetime constraints |
| Operator overload | MUST | Operation semantics |
| Template | MUST | Purpose, template parameters and constraints |
| Data member | MUST | Meaning and applicable constraints |
| Global variable | MUST | Purpose, lifetime and access restrictions |
| Constant | MUST | Meaning, units and basis for its value where applicable |
| Functional macro | MUST | Purpose, parameters and side effects |
| Function pointer or callback type | MUST | Calling contract, thread and lifetime |
| Forward declaration | MAY refer to the authoritative definition | Contract on the definition |
| Include guard or `#pragma once` | Exempt | — |
| `#include` | MUST when the dependency is non-obvious | Reason for the dependency |
| Friend declaration | MUST when the access grant is non-obvious | Reason for granting access |

Applicable declarations in H1–H3 MUST reach 100% documentation coverage. Count each required semantic declaration once at its authoritative declaration or definition. Coverage requires a complete comment or a valid reference permitted by section 7.

## 2. Doxygen syntax

Use English Doxygen comments for required declaration documentation. Use one leading `///` line for a simple declaration, or a tagged `/** ... */` block for a detailed contract. Limit leading comment content to 75 characters per line and begin each block paragraph with an `@` tag.

### 2.1 Multiline documentation

~~~cpp
/** @brief Resolves a plugin identifier in the current registry.
 * @param Id Identifier issued by this registry.
 * @return The borrowed instance, or nullptr if the identifier is unknown.
 * @par Lifetime
 * The instance is valid until the plugin is removed from this registry.
 */
const FPluginInstance* FindPlugin(FPluginId Id);
~~~

### 2.2 Short documentation

~~~cpp
/// Maximum number of plugins loaded at once.
constexpr std::size_t MaxLoadedPlugins = 256;
~~~

### 2.3 Trailing documentation

Use `///<` for a short enum value, field or constant. Limit its content to 25 characters and align trailing comments within an enum. When a value needs a longer explanation, use leading comments for every value in that enum.

~~~cpp
/// Lifecycle state of a registered plugin.
enum class EPluginState
{
	Unloaded,    ///< No plugin image loaded.
	Loading,     ///< Loading the plugin.
	Initialized, ///< Initialization done.
	Running,     ///< Accepting calls.
	Stopping,    ///< Draining active calls.
	Failed       ///< Lifecycle failed.
};
~~~

Use ordinary `//` and `/* ... */` comments for implementation rationale. Required declaration documentation uses the Doxygen forms above.

## 3. File headers

Place the Doxygen file comment immediately after the copyright notice and before the include guard or `#pragma once`. Summarize the file's responsibility and name its owning module.

| Field | Requirement | Purpose |
| --- | --- | --- |
| `@file` | MUST | Identifies the file documentation |
| `@brief` | MUST | Summarizes the file's responsibility |
| `@ingroup` | MUST when the project has an applicable Doxygen group | Identifies the established module group |
| `@details` | SHOULD | Explains the file's role and constraints |
| `@note` | MUST when applicable | Records important additional constraints |
| `@warning` | MUST when applicable | Identifies important risks |
| `@see` | SHOULD | Points to related interfaces or documents |
| Copyright and license | Follow project policy | Records the applicable notice |

Name the owning module in `@brief` or `@details` when no applicable Doxygen group exists. Use `@author`, `@date` or `@version` only where project policy calls for them.

The examples in this standard use illustrative names and contracts.

~~~cpp
// Copyright (c) 2026 Nelaric Contributors
/** @file PluginRuntime.h
 * @brief Declares lifecycle interfaces for the PluginRuntime module.
 * @details Covers discovery, registration, initialization and unloading.
 * @note Lifecycle operations run on the plugin management thread.
 * @see FPluginRegistry
 */
#pragma once
~~~

## 4. Functions

### 4.1 Required fields

| Field | Requirement |
| --- | --- |
| `@brief` | MUST for every function. A valid short comment supplies the summary implicitly. |
| `@param` | MUST for every named function parameter. Use its declaration name and explain direction, range, units or special values as applicable. |
| `@tparam` | MUST for every template parameter. State its purpose and applicable constraints. |
| `@return` | MUST for every non-`void` return type. Describe success, failure and special values where applicable. |
| `@retval` | MAY replace `@return` to describe the individual results. |
| `@throws` | MUST for exceptions a caller needs to handle or understand. |
| `@pre` | MUST when the caller must satisfy a precondition. |
| `@post` | MUST for non-obvious postconditions. |
| `@warning` | MUST for important usage risks. |
| `@deprecated` | MUST for deprecated interfaces. State the replacement or migration path where available. |
| `@since` | MUST when project policy requires the introduction version. |
| `@see` | SHOULD when related interfaces exist. |

The same parameter and template parameter rules apply to constructors, operators and other applicable declarations. Use only the fields that apply to the declaration.

The L4 comment on the authoritative declaration MUST identify applicable caller preconditions, checks performed or delegated by the callee, and guarantees on each outcome. [Interface contracts and validation responsibility](ValidationResponsibility.md)

### 4.2 Applicable contracts

Record each applicable contract. Use a standard Doxygen tag where it conveys the information, or an `@par` heading such as `@par Ownership`. Use the declaration or a reference to its authoritative contract.

| Contract | Required information where applicable |
| --- | --- |
| Ownership | Resource ownership and responsibility for release |
| Lifetime | Validity of objects, results, references and handles |
| Thread Safety | Supported concurrent access and synchronization |
| Thread Affinity | Required calling and callback threads |
| Reentrancy | Whether reentry is allowed and under which conditions |
| Blocking | Whether the operation can block its caller |
| Side Effects | Changes to state, I/O, resources and callbacks |
| Complexity | Cost that matters to the caller |
| Exception Safety | Guarantees if an exception is raised |
| Failure | State and recovery after failure or partial success |
| Cancellation | How to cancel and when cancellation takes effect |
| Security | Trust boundaries, permissions and validation requirements |
| Compatibility | Stability, deprecation and migration requirements |
| ABI | Calling convention, layout, versioning and cross-module ownership |

~~~cpp
/** @brief Unloads a registered plugin.
 * @param[in] Id Unique identifier of the target plugin.
 * @retval EResult::Success The plugin was unloaded.
 * @retval EResult::NotFound No matching plugin exists.
 * @retval EResult::Busy The plugin has active calls.
 * @pre The runtime is initialized.
 * @post On success, the registry entry is removed.
 * @post A Busy result preserves the registered instance and its state.
 * @par Thread Affinity
 * Call on the plugin management thread.
 * @par Blocking
 * May wait for plugin shutdown to finish.
 * @par Reentrancy
 * Call only outside a plugin lifecycle callback.
 * @par Side Effects
 * Invokes the shutdown callback and releases the plugin's shared library.
 * @warning Keep borrowed plugin references out of the shutdown path.
 * @see LoadPlugin
 * @see AcquirePlugin
 */
EResult UnloadPlugin(FPluginId Id);
~~~

## 5. Classes and structs

Document the responsibility and scope of every class and struct. Types that manage state, resources or concurrent access MUST describe the relevant ownership, lifetime, synchronization and invariants. Document private members with the same minimum requirement for their meaning and constraints.

~~~cpp
/** @brief Maintains the registry of loaded plugins.
 * @par Responsibilities
 * Stores plugin metadata and gives callers access to registered instances.
 * @par Scope
 * The plugin manager handles dynamic library loading.
 * @par Ownership
 * Owns each registered plugin instance.
 * @par Lifetime
 * The registry outlives every handle it issues.
 * @par Thread Safety
 * Supports concurrent reads. Writes take the registry's exclusive lock.
 * @par Invariants
 * Plugin identifiers are unique and each entry owns a valid instance.
 * @see FPluginManager
 */
class FPluginRegistry
{
public:
	/** @brief Returns the count of registered plugins.
	 * @return The number of entries, including disabled plugins.
	 */
	std::size_t GetPluginCount() const;

private:
	/// Synchronizes access to the registry state.
	mutable std::shared_mutex Mutex;

	/// Registered instances keyed by their unique plugin identifiers.
	std::unordered_map<FPluginId, FPluginInstance> Plugins;
};
~~~

## 6. Header levels

| Level | Header type | Required detail |
| --- | --- | --- |
| H1 | Public API, plugin SDK or stable ABI | Complete interface contract, including applicable compatibility, security and lifetime guarantees |
| H2 | Cross-module interfaces or core runtime | Complete internal contract, including concurrency and module boundaries |
| H3 | Module-private headers | Basic documentation for each required declaration and all applicable internal contracts |
| H4 | Third-party or generated headers | Exempt from manual documentation requirements |

H1–H3 apply the same 100% coverage requirement. The level determines the required detail. Maintain generated header documentation in the generator template, protocol definition or other authoritative source.

## 7. Exemptions and documented references

- Third-party source and generated headers are exempt from manual documentation.
- A repeated declaration or forward declaration that introduces no new contract may rely on the documented authoritative definition.
- An override with an identical contract may refer to the base declaration with `@copydoc`. A change in threading, side effects or other behavior requires its own explanation and must preserve the base contract.
- Overloads with shared semantics may reference common documentation. Document differences in parameters or behavior on the respective declarations.
- Include guards and equivalent preprocessing infrastructure are exempt.

~~~cpp
/** @copydoc IPlugin::Initialize */
EResult Initialize() override;
~~~

## 8. Automated checks

Review new and changed declarations against this standard. A baseline may track pre-existing violations while the project brings existing headers into compliance. Changes MUST avoid introducing violations.

When the full header documentation merge gate is enabled, treat the following findings as specified.

| Finding | Severity |
| --- | --- |
| Missing file documentation in an applicable header | ERROR |
| Missing documentation on a required declaration, including a type, function, member or enumerator | ERROR |
| Missing `@param` or `@tparam` for a required parameter | ERROR |
| Missing `@return` or applicable `@retval` for a non-`void` result | ERROR |
| Documented parameter name differs from the declaration | ERROR |
| A documentation reference has no valid target | ERROR |
| A required field is empty or contains placeholder text | ERROR |
| A recommended field is missing | WARNING |
| Documentation appears duplicated | WARNING |

ERROR findings block the candidate when the gate applies. Use Clang AST information for declaration and signature coverage, preprocessor information for macros, and Doxygen and project checks for documentation syntax, tags and references. Code review verifies the accuracy of the contracts and assesses documented exceptions.

Quality checks public header `@file` comments, documentation on methods in the first `public:` section, C++ Doxygen style, applicable signature fields on changed header documentation, and the API documentation build. The Clang AST report provides coverage information. Review validation responsibility and guarantees along affected call paths. [Interface contracts and validation responsibility](ValidationResponsibility.md)

## 9. Header documentation policy

1. Every project-authored header in scope MUST have file documentation.
2. Every non-exempt semantic declaration MUST have valid documentation.
3. Named function parameters, template parameters and non-`void` results MUST have corresponding descriptions.
4. The authoritative declaration MUST state every non-obvious interface contract.
5. Public interface users MUST be able to use the interface correctly from the header and its authoritative references.
6. Changes to declarations or contracts MUST update the affected documentation in the same change.
7. New code that violates a mandatory rule MUST be corrected before merge.
