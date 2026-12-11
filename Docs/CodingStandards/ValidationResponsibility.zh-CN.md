<!-- Copyright (c) 2026 Nelaric Contributors -->

# 接口契约与检查责任规范

**适用范围** 项目自有代码的接口契约与运行时检查。C 和 C++ 接口在权威声明处记录契约，具体文档格式遵循头文件注释规范。

采用契约式设计（Design by Contract，DbC）明确调用者必须保证的条件、被调用者负责的检查，以及调用结束后可以依赖的保证。调用者应能从函数声明、注释及其引用的权威契约中确定这些责任。

[English](ValidationResponsibility.md) · [头文件注释规范](HeaderDocumentation.zh-CN.md)

## 1. 检查责任唯一性原则

在同一调用链中，对于同一对象、同一状态及同一有效性条件，原则上应当仅指定一个运行时检查责任主体。被调用函数负责某项检查时，调用者只有在具备明确技术原因时才可重复检查。调用者负责建立某项保证时，被调用函数可以通过声明明确的前置条件依赖该保证。

检查责任的分配与转移必须通过接口契约明确表达。该原则适用于参数、空指针、状态、权限、资源有效性、索引边界及其他运行时检查。必须保留信任边界所要求的验证。

## 2. 函数契约字段

C 和 C++ 的 L4 可调用对象注释必须按适用情况填写以下契约字段。其他语言使用文档工具支持的等效写法。存在委托时，指明负责执行检查的被调用函数。前置条件、验证失败和后置保证应明确关联到各自的条件与调用结果。

| 字段 | 含义 |
| --- | --- |
| `@pre` | 调用者必须保证成立的前置条件。 |
| `@post` | 函数完成后由被调用者保证的条件。不同结果有不同保证时，分别说明。 |
| `@validation` | 函数自身执行的检查，以及委托给具名函数的检查。 |
| `@assumes` | 函数依赖的既有保证，例如类型或持有的资源句柄已经建立的条件。 |
| `@invariant` | 执行过程中必须保持成立的不变量。 |
| `@failure` | 检查失败时的返回或异常、可观察状态以及适用的恢复方式。 |
| `@throws` | 调用者需要处理或了解的异常。 |
| `@retval` | 特定返回值及其语义。 |
| `@sideeffects` | 函数可能产生的状态变更、外部 I/O、资源操作或回调。 |
| `@invalidates` | 函数可能使哪些条件、状态、引用或既有验证结果失效。 |

`@validation`、`@assumes`、`@failure`、`@sideeffects` 和 `@invalidates` 是项目的 Doxygen 自定义字段，由 `Doxyfile` 配置。`@pre` 用于调用者负责建立的条件，`@assumes` 用于其他既有保证。每项保证在权威契约中记录一次。

## 3. 函数检查类型

按具体条件分配检查责任。同一函数可以对不同条件承担不同职责。

| 类型 | 英文名称 | 检查责任 |
| --- | --- | --- |
| 检查型函数 | Checked Function | 主动验证指定输入及相关状态。 |
| 委托型函数 | Delegating Function | 将指定检查委托给其他函数。 |
| 契约型函数 | Contract-based Function | 依赖调用者保证声明的前置条件。 |
| 验证型函数 | Validator Function | 专门负责验证指定条件。 |

### 3.1 检查型函数

检查型函数验证指定输入或状态，并说明失败行为。示例中的非负检查由 `ProcessValue()` 执行。负数是接口支持处理的错误输入，因此应在 `@validation` 和 `@failure` 中记录。调用者可以直接将输入交给该接口检查。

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

### 3.2 委托型函数

委托型函数依赖被调用函数的权威契约。只有委托路径覆盖了实际使用条件，并保留适用的错误语义，才可依赖被委托的检查。下面的实现重复执行了已分配给 `ProcessValue()` 的非负检查。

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

以下声明明确了委托关系，并沿用 `ProcessValue()` 的失败行为。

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

### 3.3 契约型函数

契约型函数适用于已经建立前置条件的调用链，如内部实现和性能敏感路径。应限制其可见性，让能够提供所需保证的调用者使用。断言可以帮助发现前置条件违规。公共入口必须对需要验证的外部输入执行运行时检查。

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

### 3.4 验证型函数

验证型函数集中管理一项验证逻辑，使多个入口共享相同规则。调用链应复用仍然有效的验证结果。结果的有效性取决于验证时观察的对象和状态。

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

## 4. 检查与实现分离原则

多个入口共享实现并分别承担检查责任时，应由各入口验证其路径所需的条件，共享实现依赖明确的前置条件。下例的两条路径各执行一次非负检查。`PrepareProcessing()` 必须保持 `ProcessImpl()` 依赖的前置条件成立。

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

## 5. 通过类型系统表达检查责任

条件允许时，应通过类型系统表达已经验证的条件。例如，对原始路径和已验证路径使用不同类型。

~~~cpp
EResult LoadFile(const FRawPath& Path);
EResult LoadValidatedFile(const FValidatedPath& Path);
~~~

`FValidatedPath` 只能通过规定的验证流程创建，并应限制可能破坏类型保证的操作。类型保证的范围应明确。文件系统、权限等依赖可变外部状态的条件，必须在使用时仍然有效。

## 6. 检查结果的有效性

检查只对其所观察的对象及状态建立保证。以下情况允许或要求重新检查。

- 对象状态发生变化。
- 资源可能被其他线程释放。
- 权限或安全上下文发生变化。
- 锁被释放或同步条件发生变化。
- 数据跨越进程、插件或其他信任边界。
- 外部环境发生变化。
- 检查与使用之间存在竞态条件。
- 安全规范要求纵深防御。
- 检查承担不同的错误处理或状态保护责任。

存在检查与使用之间的竞态时，必须使用适当的锁、事务、原子操作或能保持生命周期的资源句柄，覆盖检查和使用过程。有意重复检查时，必须就近说明技术原因。

~~~cpp
// RATIONALE:
// Revalidate while holding the lock through use. The previous check
// may predate the release of the resource by another thread.
~~~

## 7. 强制性代码规范

| 编号 | 规范等级 | 要求 |
| --- | --- | --- |
| VAL-001 | MUST | 函数必须明确其适用的检查责任。 |
| VAL-002 | MUST | 调用者必须满足被调用函数声明的前置条件。 |
| VAL-003 | MUST | 只在具备技术原因时重复执行已得到保证的检查。 |
| VAL-004 | MUST | 调用者只能依赖接口契约中声明的检查行为。 |
| VAL-005 | MUST | 检查责任发生变化时，同步更新接口注释及受影响的调用者。 |
| VAL-006 | MUST | 明确检查失败时的行为及相关状态。 |
| VAL-007 | MUST | 消除重复检查时，必须保留安全边界要求的验证。 |
| VAL-008 | MUST | 明确既有检查结果的有效范围及失效条件。 |
| VAL-009 | MUST | 在公共接口对必须验证的外部输入执行运行时检查。调试断言可辅助发现违规。 |
| VAL-010 | MUST | 有意保留的重复检查必须说明技术原因。 |
| VAL-011 | SHOULD | 将输入验证与内部业务实现分离。 |
| VAL-012 | SHOULD | 优先通过类型系统表达已经验证的条件。 |
| VAL-013 | SHOULD | 集中维护具有相同语义的验证逻辑。 |
| VAL-014 | SHOULD | 限制依赖调用者保证的内部函数的可见性。 |

## 8. 自动化检查

项目应结合静态分析、Clang AST、自定义检查器、单元测试及代码审查，识别缺失的契约字段、可判定的前置条件违规及重复检查。

现有 Quality 检查负责头文件注释格式、已支持的签名字段和 Doxygen 文档构建。Clang AST 报告提供声明与文档覆盖信息。代码审查须沿变更涉及的调用链核对检查归属、适用字段、失败后的状态和结果失效条件，并评估重复检查的原因。

虚函数、动态链接、函数指针、插件回调及运行时状态会限制静态分析能证明的范围。跨信任边界、并发或依赖外部状态的保证应结合实现与相应测试审查。

## 9. 与注释级别的关系

本规范沿用项目源码注释规范的 L0–L5 分层。L4 是记录检查责任的权威位置，相关要求适用于头文件中的可调用对象声明。

| 层级 | 应记录的检查责任 |
| --- | --- |
| L0 项目架构 | 跨进程、跨插件或其他信任边界的验证策略。 |
| L1 子系统与模块 | 模块或作用域共享的检查约束与责任。 |
| L2 源文件 | 文件的整体检查策略及其适用范围。 |
| L3 类型 | 状态不变量，以及数据或句柄的有效范围与失效条件。 |
| L4 可调用对象 | 检查责任、前置条件、后置条件及适用的失败保证。 |
| L5 局部实现 | 局部数据约束、特殊检查和重复检查的技术原因。 |
