<!-- Copyright (c) 2026 Nelaric Contributors -->

# Interface contracts and validation responsibility

**Scope** Interface contracts and runtime checks in project-authored code. Document C and C++ interface contracts on their authoritative declarations using the header file documentation standard.

Use Design by Contract (DbC) to specify what callers must guarantee, what the callee checks, and what the callee guarantees after the call. Callers should be able to determine those responsibilities from the declaration, its comment, and any referenced authoritative contract.

[简体中文](ValidationResponsibility.zh-CN.md) · [Header file documentation standard](HeaderDocumentation.md)

## 1. Responsibility for runtime checks

Assign one owner for a runtime check on the same object, in the same state, for the same validity condition along a call chain. A caller may repeat a callee's check when a documented technical reason warrants it. A callee may rely on a caller's guarantee by stating it as an explicit precondition.

Document every assignment or transfer of validation responsibility in the interface contract. Apply this principle to parameter, null, state, permission, resource validity, bounds, and other runtime checks. Preserve the validation required at trust boundaries.

## 2. Function contract fields

At L4, C and C++ callable comments MUST use the applicable contract fields below. For other languages, use the corresponding form supported by their documentation tools. Identify the callee that performs a delegated check. State which condition or outcome each precondition, validation failure, and postcondition applies to.

| Field | Meaning |
| --- | --- |
| `@pre` | Preconditions that the caller must satisfy. |
| `@post` | Conditions that the callee guarantees after the call. Specify the guarantee for each applicable outcome. |
| `@validation` | Checks the function performs and any checks it delegates to named callees. |
| `@assumes` | Established guarantees the function relies on, such as a condition already guaranteed by a type or a held resource handle. |
| `@invariant` | Conditions that must hold throughout execution. |
| `@failure` | The return or exception on validation failure, the observable state, and how recovery works when applicable. |
| `@throws` | Exceptions that callers need to handle or understand. |
| `@retval` | A specific return value and what it means. |
| `@sideeffects` | Changes to state, external I/O, resource operations, or callbacks. |
| `@invalidates` | Conditions, state, references, or validation results that the function can invalidate. |

`Doxyfile` defines `@validation`, `@assumes`, `@failure`, `@sideeffects`, and `@invalidates` as project Doxygen fields. Use `@pre` for guarantees the caller establishes and `@assumes` for other established guarantees. Record each guarantee once in its authoritative contract.

## 3. Function types by validation responsibility

Assign responsibility per condition. A function can take on different responsibilities for different conditions.

| Function type | Validation responsibility |
| --- | --- |
| Checked Function | Actively validates specified inputs and relevant state. |
| Delegating Function | Delegates specified checks to another function. |
| Contract-based Function | Relies on the caller to satisfy stated preconditions. |
| Validator Function | Performs a specified check as its primary responsibility. |

### 3.1 Checked function

A checked function validates the specified input or state and explains what happens on failure. In this example, `ProcessValue()` owns the range check. Negative values are supported error inputs, so the contract describes them in `@validation` and `@failure`. The caller can rely on the check at this entry point.

~~~cpp
/** @brief Processes the specified value.
 * @param Value Value to process.
 * @validation Verifies that Value is non-negative.
 * @failure Returns InvalidArgument before processing begins.
 * @retval EResult::Success Processing completed successfully.
 * @retval EResult::InvalidArgument The value is negative.
 */
EResult ProcessValue(int32 Value)
{
    if (Value < 0)
    {
        return EResult::InvalidArgument;
    }

    return Process(Value);
}
~~~

### 3.2 Delegating function

A delegating function relies on the callee's authoritative contract. It can rely on a delegated check when the call path covers the relevant condition before use and preserves the applicable failure behavior. This implementation repeats the range check already assigned to `ProcessValue()`.

~~~cpp
EResult ForwardValue(int32 Value)
{
    if (Value < 0)
    {
        return EResult::InvalidArgument;
    }

    return ProcessValue(Value);
}
~~~

The following declaration records the delegation and preserves the failure behavior of `ProcessValue()`.

~~~cpp
/** @brief Processes a value through the standard processing path.
 * @param Value Value to process.
 * @validation Delegates the non-negative check to ProcessValue().
 * @failure Returns InvalidArgument before processing begins.
 * @retval EResult::Success Processing completed successfully.
 * @retval EResult::InvalidArgument The value is negative.
 * @see ProcessValue
 */
EResult ForwardValue(int32 Value)
{
    return ProcessValue(Value);
}
~~~

### 3.3 Contract-based function

Use a contract-based function where the call chain already establishes the precondition, such as an internal implementation or a performance-sensitive path. Limit the function's visibility to callers that can supply the required guarantee. Assertions can help detect precondition violations. Public entry points MUST perform required runtime checks on external input.

~~~cpp
/** @brief Processes a previously validated value.
 * @param Value Value to process.
 * @pre Value is non-negative.
 * @return Processing result.
 */
static EResult ProcessValidatedValue(int32 Value)
{
    return Process(Value);
}
~~~

### 3.4 Validator function

Use a validator to centralize a specific rule so multiple entry points can apply it consistently. Reuse a check result along the call chain while the object and state observed during validation remain valid.

~~~cpp
/** @brief Checks the range of the specified processing value.
 * @param Value Value to validate.
 * @validation Checks whether Value is non-negative.
 * @return True if Value is non-negative, otherwise false.
 * @sideeffects None.
 */
bool ValidateValue(int32 Value)
{
    return Value >= 0;
}
~~~

## 4. Separate validation from processing

When entry points share processing logic and carry their own validation responsibilities, put the shared processing in an internal function with explicit preconditions. Each path below checks the value once. `PrepareProcessing()` must preserve the preconditions of `ProcessImpl()`.

~~~cpp
/** @brief Processes a validated value.
 * @param Value Value to process.
 * @pre Value is non-negative.
 * @return Processing result.
 */
static EResult ProcessImpl(int32 Value)
{
    return Process(Value);
}

/** @brief Processes an externally supplied value.
 * @param Value Value to process.
 * @validation Uses ValidateValue() to check the value range.
 * @failure Returns InvalidArgument before processing begins.
 * @return Processing result or validation error.
 */
EResult ProcessValue(int32 Value)
{
    if (!ValidateValue(Value))
    {
        return EResult::InvalidArgument;
    }

    return ProcessImpl(Value);
}

/** @brief Prepares and processes an externally supplied value.
 * @param Value Value to process.
 * @validation Uses ValidateValue() to check the value range.
 * @failure Returns InvalidArgument before preparation or processing.
 * @return Processing result or validation error.
 */
EResult PrepareAndProcessValue(int32 Value)
{
    if (!ValidateValue(Value))
    {
        return EResult::InvalidArgument;
    }

    PrepareProcessing(Value);
    return ProcessImpl(Value);
}
~~~

## 5. Express validation in the type system

When practical, use the type system to represent validated conditions. For example, use distinct types for raw and validated paths.

~~~cpp
EResult LoadFile(const FRawPath& Path);
EResult LoadValidatedFile(const FValidatedPath& Path);
~~~

Allow creation of `FValidatedPath` only through the designated validation process. Restrict operations that can invalidate its guarantees, and document what those guarantees cover. When a condition depends on mutable external state such as the file system or permissions, ensure the condition still holds at the point of use.

## 6. Validity of check results

A check establishes a condition for the object and state it observed. Revalidation may be justified or required in the following cases.

- The object's state changes.
- Another thread may release the resource.
- Permissions or the security context change.
- A lock is released or synchronization conditions change.
- Data crosses a process, plugin, or other trust boundary.
- The external environment changes.
- A race exists between the check and its use.
- A security standard requires defense in depth.
- Checks serve different error-handling or state-protection responsibilities.

When a race exists between validation and use, use a lock, transaction, atomic operation, or resource handle that preserves validity through use. Document the technical reason for every intentional repeat check near the implementation.

~~~cpp
// RATIONALE:
// Revalidate while holding the lock through use. The previous check
// may predate the release of the resource by another thread.
~~~

## 7. Coding rules

| ID | Level | Requirement |
| --- | --- | --- |
| VAL-001 | MUST | Specify each function's applicable validation responsibilities. |
| VAL-002 | MUST | Satisfy the preconditions declared by the callee. |
| VAL-003 | MUST | Repeat an already guaranteed check only when a technical reason warrants it. |
| VAL-004 | MUST | Rely only on validation behavior documented in the interface contract. |
| VAL-005 | MUST | Update interface comments and affected callers when validation responsibility changes. |
| VAL-006 | MUST | Specify what happens when validation fails and what state the system is left in. |
| VAL-007 | MUST | Preserve validation required at security boundaries when removing duplicate checks. |
| VAL-008 | MUST | Specify the scope and invalidation conditions of check results. |
| VAL-009 | MUST | Perform required runtime validation of external input at public interfaces. Use debug assertions as supplemental checks. |
| VAL-010 | MUST | Document the technical reason for every intentional duplicate check. |
| VAL-011 | SHOULD | Separate input validation from internal processing. |
| VAL-012 | SHOULD | Prefer using the type system to express validated conditions. |
| VAL-013 | SHOULD | Centralize validation logic with the same semantics. |
| VAL-014 | SHOULD | Restrict the visibility of internal functions that rely on caller guarantees for validation. |

## 8. Automated checks

Use static analysis, Clang AST information, linters, unit tests, and code review to find missing contract fields, detectable precondition violations, and redundant checks.

Quality checks cover header comment format, supported signature fields, and the Doxygen documentation build. The Clang AST report provides declaration and documentation coverage information. Code review must trace validation ownership, applicable fields, failure state, and invalidation along affected call paths and assess the reasons for repeated checks.

Virtual dispatch, dynamic linking, function pointers, plugin callbacks, and runtime state limit what static analysis can prove. Review contracts at trust boundaries and those involving concurrency or external state against the implementation and applicable tests.

## 9. Relationship to comment levels

Use the project's L0–L5 hierarchy. The L4 callable comment is the authoritative place to describe validation responsibility for a callable declared in a header.

| Level | Validation responsibility to document |
| --- | --- |
| L0 Project architecture | Validation policy across processes, plugins, and other trust boundaries. |
| L1 Subsystem or module | Validation constraints and ownership shared by a module or scope. |
| L2 Source file | File-wide validation strategy and where it applies. |
| L3 Type | State invariants, valid ranges, and invalidation conditions for data or handles. |
| L4 Callable | Validation responsibility, preconditions, postconditions, and applicable failure guarantees. |
| L5 Local implementation | Local data constraints, special checks, and the reasons for repeated checks. |
