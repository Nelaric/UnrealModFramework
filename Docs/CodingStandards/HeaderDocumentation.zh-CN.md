<!-- Copyright (c) 2026 Nelaric Contributors -->

# 头文件注释规范

**英文名称** Header File Documentation Standard

**文档状态** 建议稿

**适用范围** 项目自有 C 和 C++ 头文件，包含扩展名为 `.h` / `.hpp` / `.hh` / `.hxx` 等的文件。

头文件是接口的权威文档。开发者必须能够通过阅读头文件及其引用的契约正确使用接口。接口契约应记录在权威声明处。内联函数或模板的实现在头文件中时，非显而易见的实现原因应就近记录在相关代码旁。

语言、准确性、就近维护及同步更新沿用通用规范。实现文件按需记录实现原因、不变量及局部约束。[源代码注释规范](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Development.zh-CN.md#%E6%BA%90%E4%BB%A3%E7%A0%81%E6%B3%A8%E9%87%8A%E8%A7%84%E8%8C%83) · [English](HeaderDocumentation.md)

## 1. 头文件强制注释范围

| 声明对象 | 要求 | 最低要求 |
| --- | --- | --- |
| 头文件本身 | 必须 | 文件职责、所属模块 |
| 命名空间 | 首次权威声明必须 | 职责、作用域 |
| 类 | 必须 | 职责、适用契约 |
| 结构体 | 必须 | 用途、数据约束 |
| 联合体 | 必须 | 用途、有效成员及访问约束 |
| 枚举 | 必须 | 枚举用途 |
| 枚举成员 | 必须 | 各枚举值的语义 |
| 概念（Concept） | 必须 | 约束条件及语义要求 |
| 类型别名 | 必须 | 类型的用途及语义 |
| 公共成员函数 | 必须 | 完整接口契约 |
| 受保护成员函数 | 必须 | 功能及继承约束 |
| 私有成员函数 | 必须 | 功能及适用的内部约束 |
| 自由函数 | 必须 | 完整接口契约 |
| 构造函数 | 必须 | 初始化行为及前置条件 |
| 析构函数 | 必须 | 资源释放及生命周期约束 |
| 运算符重载 | 必须 | 运算语义 |
| 模板 | 必须 | 用途、模板参数及约束 |
| 成员变量 | 必须 | 数据含义及适用约束 |
| 全局变量 | 必须 | 用途、生命周期及访问限制 |
| 常量 | 必须 | 含义、单位及取值依据（如适用） |
| 功能性宏定义 | 必须 | 用途、参数及副作用 |
| 函数指针与回调类型 | 必须 | 调用契约、线程及生命周期 |
| 前向声明 | 可以引用权威定义 | 由权威定义提供契约 |
| Include Guard 或 `#pragma once` | 豁免 | — |
| `#include` | 依赖不明显时必须 | 说明引入依赖的原因 |
| 友元声明 | 访问授权不明显时必须 | 说明授权原因 |

H1–H3 头文件中适用的声明，文档覆盖率必须达到 100%。以强制范围内的语义声明为计数单位，在权威声明或定义处计算一次。完整的文档注释或符合第 7 节的有效引用均计入覆盖。

## 2. 统一注释语法

强制声明文档统一采用英文 Doxygen 注释。简短说明使用单行前置 `///`，详细契约使用带标签的 `/** ... */` 注释块。前置注释每行内容最多 75 字符，块注释每段以 `@` 标签开头。

### 2.1 多行文档注释

~~~cpp
/** @brief Resolves a plugin identifier in the current registry.
 * @param Id Identifier issued by this registry.
 * @return The borrowed instance, or nullptr if the identifier is unknown.
 * @par Lifetime
 * The instance is valid until the plugin is removed from this registry.
 */
const FPluginInstance* FindPlugin(FPluginId Id);
~~~

### 2.2 简短文档注释

~~~cpp
/// Maximum number of plugins loaded at once.
constexpr std::size_t MaxLoadedPlugins = 256;
~~~

### 2.3 行尾文档注释

语义简短的枚举成员、字段或常量可以使用 `///<`。尾注内容最多 25 字符，在同一枚举中对齐。任一枚举值需要较长说明时，整个枚举统一使用前置注释。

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

普通 `//` 和 `/* ... */` 用于解释实现原因。强制声明文档采用上面的 Doxygen 形式。

## 3. 头文件文件头

文件级 Doxygen 注释放在版权声明之后，并位于 Include Guard 或 `#pragma once` 之前。文件头应概述文件职责，并标明所属模块。

| 字段 | 要求 | 用途 |
| --- | --- | --- |
| `@file` | MUST | 标识文件级文档 |
| `@brief` | MUST | 概述文件职责 |
| `@ingroup` | 项目已建立对应 Doxygen 分组时 MUST | 标明现有模块分组 |
| `@details` | SHOULD | 详细说明文件的定位及限制 |
| `@note` | 按条件 MUST | 记录重要补充约束 |
| `@warning` | 按条件 MUST | 标明重要风险 |
| `@see` | SHOULD | 关联接口或文档 |
| 版权及许可证声明 | 按项目政策执行 | 记录适用的版权及许可证信息 |

尚无适用 Doxygen 分组时，在 `@brief` 或 `@details` 中写明所属模块。`@author`、`@date`、`@version` 等元数据仅在项目政策要求时使用。

本规范的示例使用演示名称和契约。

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

## 4. 函数注释硬性要求

### 4.1 强制字段

| 字段 | 强制条件 |
| --- | --- |
| `@brief` | 每个函数必须概述功能，符合格式的简短文档注释可隐式表达。 |
| `@param` | 每个具名函数参数。使用声明中的参数名，并在适用时说明方向、范围、单位和特殊值。 |
| `@tparam` | 每个模板参数。说明用途及适用约束。 |
| `@return` | 每个非 `void` 返回类型。在适用时说明成功、失败及特殊值语义。 |
| `@retval` | 需要逐个解释特定返回值时，可以代替 `@return`。 |
| `@throws` | 存在调用者需要处理或了解的异常时。 |
| `@pre` | 存在调用前置条件时。 |
| `@post` | 存在非显而易见的后置条件时。 |
| `@warning` | 存在重要使用风险时。 |
| `@deprecated` | 接口已废弃时。有替代接口或迁移方案时一并说明。 |
| `@since` | 项目要求记录接口引入版本时。 |
| `@see` | 存在相关接口时推荐使用。 |

构造函数、运算符等声明按适用情况遵守相同的参数与模板参数要求。只填写适用字段。

权威声明处的 L4 注释必须说明适用的调用前置条件、被调用者执行或委托的检查，以及各调用结果所提供的保证。 [接口契约与检查责任规范](ValidationResponsibility.zh-CN.md)

### 4.2 适用的契约字段

存在下列约束时必须说明。优先采用适用的 Doxygen 标准标签，也可用 `@par Ownership` 等带标题的段落。契约应写在声明处，或引用其权威说明。

| 契约 | 适用时必须说明 |
| --- | --- |
| Ownership | 资源所有权及释放责任 |
| Lifetime | 对象、返回值、引用和句柄的有效期 |
| Thread Safety | 支持的并发访问及同步要求 |
| Thread Affinity | 调用及回调所需的线程 |
| Reentrancy | 是否允许重入及允许条件 |
| Blocking | 是否阻塞调用线程 |
| Side Effects | 对状态、I/O、资源及回调的影响 |
| Complexity | 对调用者有意义的复杂度 |
| Exception Safety | 抛出异常时的保证 |
| Failure | 失败或部分成功后的状态及恢复方式 |
| Cancellation | 取消方式及何时生效 |
| Security | 信任边界、权限及验证要求 |
| Compatibility | 稳定性、废弃及迁移要求 |
| ABI | 调用约定、布局、版本及跨模块所有权 |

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

## 5. 类与结构体

每个类和结构体必须说明职责与作用范围。涉及状态管理、资源管理或并发访问的类型，还必须说明适用的所有权、生命周期、同步要求及不变量。私有成员同样必须说明数据含义、功能及适用的内部约束。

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

## 6. 头文件分级

| 等级 | 类型 | 注释详细程度 |
| --- | --- | --- |
| H1 | 公共 API、插件 SDK、稳定 ABI | 完整接口契约，包括适用的兼容性、安全性及生命周期保证 |
| H2 | 跨模块共享接口、核心运行时 | 完整内部接口契约，包括并发及模块间约束 |
| H3 | 模块私有头文件 | 每个强制范围内的声明均有基础文档，并说明适用的内部契约 |
| H4 | 第三方代码、自动生成头文件 | 豁免手工注释要求 |

H1–H3 的适用声明均要求 100% 文档覆盖。等级决定契约说明的详细程度。生成头文件的文档在生成模板、协议定义或其他权威源文件中维护。

## 7. 特殊豁免与文档引用

- 第三方源代码和自动生成的头文件豁免手工注释要求。
- 不引入新契约的重复声明和前向声明可以沿用权威定义处的文档。
- 契约相同的重写函数可以通过 `@copydoc` 引用基类文档。线程要求、副作用或其他行为存在差异时，必须单独说明，并保证满足基类契约。
- 共享语义的重载可以引用同一份权威文档。各重载仍须说明自身的参数和行为差异。
- Include Guard 等纯预处理基础设施豁免。

~~~cpp
/** @copydoc IPlugin::Initialize */
EResult Initialize() override;
~~~

## 8. 自动化检查

新增或变更的声明必须按本规范审查。存量代码可以建立违规基线并逐步消除历史问题，每次变更必须避免新增违规。

完整的头文件注释合并门禁启用后，以下问题按相应等级处理。

| 检查项目 | 处理方式 |
| --- | --- |
| 适用的头文件缺少文件级文档 | ERROR |
| 类型、函数、成员变量或枚举值等强制范围内的声明缺少文档 | ERROR |
| 应记录的函数参数或模板参数缺少 `@param` 或 `@tparam` | ERROR |
| 非 `void` 返回类型缺少 `@return` 或适用的 `@retval` | ERROR |
| 文档中的参数名与声明不一致 | ERROR |
| 文档引用目标无效 | ERROR |
| 强制字段为空或使用无意义的占位文字 | ERROR |
| 推荐字段缺失 | WARNING |
| 注释内容可能重复 | WARNING |

门禁覆盖范围内的 ERROR 必须阻止候选合并。建议结合 Clang AST 检查声明和签名，结合预处理信息检查宏，并使用 Doxygen 和项目检查器校验格式、字段及引用。代码审查负责判断契约描述是否真实、准确，并审查记录的豁免。

Quality 检查公共头文件的 `@file`、首个 `public:` 区段的方法文档、C++ Doxygen 格式、变更头文件文档的适用签名字段及 API 文档生成。Clang AST 报告提供覆盖信息。审查时应沿受影响的调用链确认检查责任和保证。 [接口契约与检查责任规范](ValidationResponsibility.zh-CN.md)

## 9. 头文件注释政策

1. 适用范围内的项目自有头文件必须具有文件级文档。
2. 所有非豁免的语义声明必须具有有效文档。
3. 所有具名函数参数、模板参数和非 `void` 返回值必须有对应说明。
4. 所有非显而易见的接口契约必须记录在权威声明处。
5. 开发者必须能够依据公共接口的头文件及其权威引用正确使用接口。
6. 修改声明或接口契约时，必须在同一变更中同步更新相关文档。
7. 新增代码违反强制性注释要求时，必须修正后方可合并。
