<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Development.md) | 简体中文

# 框架开发指南

构建框架工具和 TestSuite，执行受影响目标的检查，并遵循下列项目规则。框架面向 UE 5.6.1 及更高版本。本地开发与 Development CI 以 UE 5.6.1 为基线。

## 准备环境并构建

使用 Python 3.12 和原生 C++20 工具链。在仓库根目录运行适用于构建机器的 Setup。

| 构建平台 | 工具链 | 命令 |
| --- | --- | --- |
| Windows | MSVC 和 Windows SDK | `.\Setup.bat` |
| Linux | GNU C++ | `sh Setup.sh` |
| macOS | Xcode 或命令行工具中的 AppleClang | `sh Setup.sh` |

Setup 使用 CMake 3.20 或更高版本。首次下载依赖需要网络。它校验依赖包，准备 libclang 和配套资源头，并在 `ModRuntime/Tools/build/<tool>/` 下构建 Release 版的 ModHeaderTool、ModSourceTool、ModBuildTool 和 ModSDKTool。

在仓库根目录运行 `python Setup/ConfigureTestSuite.py`，将当前发行物安装为 `TestSuite/Plugins/ModRuntime`。修改插件或工具后重新运行。若它报告已有手工安装，先移走该副本再安装仓库发行物。

使用匹配的 UE 安装构建 TestSuite。以下示例使用 Windows x64。

~~~powershell
$engine = "C:/Program Files/Epic Games/UE_5.6"
$project = (Resolve-Path "TestSuite/TestSuite.uproject").Path
$build = Join-Path $engine "Engine/Build/BatchFiles/Build.bat"
& $build TestSuiteEditor Win64 Development "-Project=$project" -Architecture=x64
& $build TestSuite Win64 Development "-Project=$project" -Architecture=x64
~~~

Linux 或 Mac 上运行引擎对应的 `Engine/Build/BatchFiles/Linux/Build.sh` 或 `Engine/Build/BatchFiles/Mac/Build.sh`。传入 `TestSuiteEditor` 或 `TestSuite`、平台、`Development`、`-Project=<TestSuite.uproject 的绝对路径>`，以及 `-Architecture=x64` 或 `-Architecture=arm64`。Linux x64 使用平台 `Linux`，Linux ARM64 使用 `LinuxArm64`，Mac 的两种架构均使用 `Mac`。

## 运行 TestSuite

将 `UMF_SDK` 设置为包含 `Engine/` 的 UE 安装根目录。Windows 也可从工程的引擎关联发现安装。需要非默认原生 Development 组合时，设置 `UMF_UBT_PLATFORM`、`UMF_UBT_ARCHITECTURE` 和 `UMF_CONFIGURATION`。在仓库根目录运行待测目标的入口。

~~~sh
python TestSuite/RunEditorTest.py
python TestSuite/RunGameTest.py
~~~

两个脚本均接受零参数，并准备所选用例的输入。根据报告的用例 ID 和诊断区分断言失败、发现错误或前置条件错误。任一情况都会产生非零退出状态。

### 准备打包后的 Game 夹具

Game 包用例使用匹配的 Cooked Game Stage，以及真实签名的 ModA、ModB 和 ModC 包。`.github/test-mod-release.json` 锁定公开的 `Nelaric/UMFCITestMod` 夹具发行。该发行提供 Windows 和 Linux 的 Development Pak 夹具。以下示例校验锁定清单、目标和摘要，并将 Windows x64 夹具安装到新目录。其他可用目标为 `windows-arm64`、`linux-x64` 和 `linux-arm64`。

~~~text
python -c "import json, sys; from pathlib import Path; sys.path.insert(0, str(Path('Scripts/CI').resolve())); from test_mod_release import install_release; install_release(json.loads(Path('.github/test-mod-release.json').read_text(encoding='utf-8')), 'windows-x64', Path('TestSuite/TestMods/Packages/Pak'))"
~~~

默认夹具根目录为 `TestSuite/TestMods/Packages`。已有不同夹具时，指定新的上级目录安装，并将 `UMF_TEST_PACKAGING_ROOT` 设为该上级目录。在 `Pak/` 下，运行器需要 `Hosts/<UBT 平台>/<架构>/Stage/` 及其同级的 `AssetRegistry.bin`，以及 `PrebuiltMods/` 内的签名包和 `Assets.json`。夹具源码位于 `TestSuite/TestMods/Source/`。生成替代夹具发行时，使用匹配的暂存游戏及发行方的打包格式和签名流程。

### 新增或修改用例

将 Python 入口放在测试模块的 `Common/TestScripts/`、`Editor/TestScripts/` 或 `Game/TestScripts/` 中。`Common` 在两个目标上运行。用例 ID 由模块、分类和相对路径组成。共享 C++ 和 Python 辅助代码放到 TestSuite 的 `Common` 或 `Infrastructure`。断言可观察行为，并按需断言准确的拒绝原因。TestSuite 以外的 Python 单元测试使用 `unittest` 和 `test_*.py`。引入新测试框架需要维护者批准。

### 验证 Native SDK 变更

先构建 TestSuite 宿主，再发布匹配的 SDK。使用该宿主的构建回执执行生成与原生宿主用例。检查 SDK 的 `Native/Include/SDK/Public/`，用 SDK 管理的编译器编译 Mod 源码。执行封包集成验证时，使用匹配发行版重建已过期的 Mod 夹具，在 Game 目标上运行已加载的 Mod。记录独立编译、Editor 和 Game 的结果以及实际验证的 Cook、加载和关闭组合。

### 验证蓝图行为父类

从同一份导出构建宿主和作者 SDK，并用匹配的 UE 编辑器打开作者工程。选择导出的行为父类，编译一个在 Hook 或 Event 覆写中以 Self 为目标调用公开 API 的蓝图，并与扩展清单一起打包。核对各个作者 SDK 类型头文件定义了自己的类并包含其父类头文件。在游戏源头文件齐备的工程中编译宿主 SDK。在游戏中对匹配的源对象执行对应操作，确认不匹配的源对象会跳过继承的覆写。对于 On 覆写，核对 **Next Mod Hook** 调用一次的行为，并按现有 continuation 规则验证遗漏和重复调用。记录实际验证的工程、UE 目标以及 Cook 和加载路径。

## 运行本地检查

从仓库根目录运行与变更相关的命令。格式检查使用 Python 3.12、clang-format 18.1.8、Ruff 0.11.13 和 .NET SDK 10。`dotnet tool restore` 按仓库清单安装 CSharpier 1.3.0。以下两项公共 API 检查无需编译 UE 即可执行。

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

`check_text.py` 检查编码和换行。`check_format.py` 检查 C++、UE C# 和 Python 的格式。Ruff 检查 Python 导入与代码规则。公共 API 检查校验头文件覆盖范围、消费者区段和 Doxygen 格式。输入变化时按[生成命令](#api-文档)重新生成参考文档。PR 中记录实际执行的检查及结果。

## 编码规范

同时遵守项目规则和 Epic C++ 规范。发现冲突时报告具体条款。项目例外须经维护者批准，并说明原因、范围和替代方案。Epic 要求仍然适用。 [Epic C++ 编码规范](https://dev.epicgames.com/documentation/unreal-engine/epic-cplusplus-coding-standard-for-unreal-engine)

### C++ 与模块边界

- 项目自有的非反射接口和类型使用 `Mod::`。反射类型在全局作用域声明，保留 UE 类型前缀。全局名称可使用 `Nelaric` 前缀，`Mod::` 内省略。检查名称冲突。
- 所有项目自有 `UCLASS` 都显式使用 `MinimalAPI`，包括私有、Editor 和测试类。反射类声明禁止使用类级 `*_API` 宏。仅导出跨模块所需的单个非内联成员。向蓝图开放受支持的操作。
- 公共头文件可独立包含。实现头文件、具体集成及供应商 SDK 放在私有或可选模块。仅当公共头文件需要时，才在 `.Build.cs` 中公开依赖。Runtime 独立于 Editor 和游戏专属模块，禁止循环依赖。新增模块记录职责、依赖及支持目标。
- 面向 UE 的接口使用 UE 类型，独立原生扩展使用已发布的 C ABI 类型。优先用类型化常量及窄接口。新增宏须说明理由并符合 Epic 命名规则。C++ 使用 clang-format，UE C# 使用 CSharpier。

### 公共 API、失败与 Doxygen

明确所有权、调用与回调线程、作用域及关闭行为。公共异步操作默认在 Game Thread 回调。提供取消句柄和有界工作，存在相应回调时只执行一次终态回调。说明工作提交后的取消语义。在异步执行和清理期间保障对象生命周期。无效输入、不兼容及 I/O 失败返回稳定的结构化错误。断言保护内部不变量。报告公共 API、包和 ABI 版本变化及可观察的副作用。

消费者入口放在类开头及反射宏之后的首个 `public:` 区段。需要暴露框架集成或 Unreal 生命周期方法时，放入紧随其后的 `public:` 区段，两个区段之间不加其他访问说明符。实现细节设为私有或受保护。框架内部接入约定不授予权限。

公共声明遵循下文的契约和 Doxygen 格式要求。 [源代码注释规范](#源代码注释规范)

### 源代码注释规范

本规范适用于框架、可执行工具、共享库及插件的项目自有源代码、公共接口和技术文档。记录读者理解模块职责、安全调用接口和修改代码所需的信息。

| 等级 | 含义 |
| --- | --- |
| `MUST`（必须） | 必须遵守。确需例外时，按项目的例外流程说明原因并取得相关模块维护者的批准。 |
| `SHOULD`（应当） | 默认遵守。有具体技术理由时可调整。 |
| `MAY`（可以） | 按需采用。 |

#### 编写与维护

- 注释必须准确描述实际行为、适用的契约或明确标识的设计意图。说明对调用方或维护者有影响的决策理由、保证、约束、不变量及风险。
- 优先用清晰的命名、类型和抽象直接表达行为，按需用断言、静态检查及测试落实要求。按准确性、必要性、可维护性及对读者的帮助评估注释。注释的数量与详略由契约需要决定。
- 注释必须放在所描述的声明或实现附近。共享规范集中维护于一处权威文档或声明，其他相关文件和模块引用该出处。
- 变更使注释、接口文档、设计说明或示例失效时，必须在同一变更中更新或移除。及时清理过期、重复、误导性注释和已注释掉的无用代码。线程安全、信息安全及兼容性承诺必须有可验证的行为依据。
- 项目自有源码注释、文档字符串、公共 API 文档和主要开发者文档使用英文。引用原文或维护本地化文档时，可以保留其他语言。统一术语，明确行为主体，并遵循语言、模块和文档工具的语法与格式。源码注释受行宽限制时，将较长的命令或链接放入关联文档。
- 注释和示例须排除凭据、个人敏感信息及其他保密内容。敏感值用占位符表示。

#### 分层注释与文档要求

| 层级 | 位置 | 要求 |
| --- | --- | --- |
| L0 | 项目架构 | 维护可执行程序、核心库、插件、进程及其相互关系的架构总览，说明组件依赖、生命周期及信任边界。 [框架设计](Design.zh-CN.md) |
| L1 | 子系统或模块 | 为主要子系统、模块、共享库和独立工具维护易于查找的文档，优先放在所属目录的 `README.md` 中。说明职责与边界、入口、依赖及其方向、支持目标和生命周期。按需说明数据流、线程、所有权、不变量、失败及恢复。 |
| L2 | 源文件 | 对职责、平台约束、协议或机制不易判断的文件，必须说明定位、重要限制和相关引用。简单文件可按需简述。公共 C++ 头文件遵循下文的 `@file` 要求。 |
| L3 | 类型或接口 | 记录公共及跨模块类型、数据结构与公开的值、SDK 类型以及承载重要契约的内部抽象的职责和适用契约。 |
| L4 | 函数或方法 | 记录公共 API、蓝图入口、SDK 和其他跨边界入口、消费者或派生类型依赖的声明，以及存在隐含行为的内部函数的适用契约。 |
| L5 | 局部实现 | 在相关代码旁说明非显而易见的算法推理、边界条件、同步与锁顺序、内存及资源安全依据、平台处理、规避措施和重要优化。较长的解释可就近概述，再引用设计、测试或基准测试。 |

重要架构决策应以架构决策记录（ADR）说明背景、决策、备选方案、理由和影响，并由受影响的模块引用。作者和变更历史由 Git 记录。保留必要的版权及许可证声明。采用 SPDX 标识时，必须与该文件实际适用的许可证一致。 [版权及文件格式](#版权及文件格式)

#### 声明处的接口契约

公共契约记录在使用方可见的权威声明处。实现处说明局部约束及实现选择的理由。能由命名、类型或既有公共契约完整表达的细节，可由这些机制承载。采用语言和项目支持的文档形式，例如 C++ 的 Doxygen 和 Python 的 PEP 257 文档字符串。

| 契约 | 适用时必须说明的内容 |
| --- | --- |
| 行为与入参 | 可观察行为、输入范围、单位、编码、空值及特殊值的语义。 |
| 结果与错误 | 返回值语义、错误码或支持的异常、部分成功、失败后的状态及恢复方式。 |
| 前置与后置条件 | 调用前必须满足的条件及操作完成后的状态保证。 |
| 所有权与生命周期 | 分配与释放责任、借用关系、有效期及句柄失效条件。 |
| 并发与重入 | 线程安全、调用与回调线程、锁要求、阻塞及重入限制。 |
| 副作用与状态 | 外部 I/O、共享状态、发出的事件、资源消耗及状态转换。 |
| 成本与时序 | 对调用方有实质影响的复杂度或性能保证、超时、取消和顺序。 |
| 兼容性与安全 | API、ABI 或协议的稳定性，废弃与迁移要求，信任边界及安全调用的前置条件。 |

#### C++ 与 Doxygen 格式

- 公共头文件在版权声明后紧接 Doxygen `@file`。声明前的单行注释使用 `///`，多行注释使用带标签的 `/** ... */` 注释块。每行注释内容最多 75 字符，块注释每段以 `@` 标签开头。
- 值和字段的简短尾注使用 `///<`，内容最多 25 字符，并在同一枚举中对齐。任一枚举值需要较长说明时，该枚举的所有值统一使用前置注释。
- 按适用契约使用 `@param`、`@return`、`@pre`、`@post`、`@note`、`@warning`、`@see`、`@deprecated` 等标签。所有权、生命周期和线程等独立小节可用 `@par`。

#### 框架边界契约

模块、进程、语言、动态库及独立发布的组件之间存在边界时，按实际情况记录以下契约。

| 边界 | 适用时必须说明的内容 |
| --- | --- |
| Mod 与 World 生命周期 | 准入、加载、初始化、就绪、关闭和卸载的顺序，句柄及作用域的有效期，以及卸载期间对活动调用、回调和后台工作的约束。 |
| 公共 API 与已发布的 C ABI | 版本及稳定性承诺、调用约定、布局、扩展规则和兼容策略。 |
| 跨模块资源 | 哪一侧分配及释放资源、释放入口、句柄有效期，以及边界上的错误和异常处理方式。 |
| 进程间与网络协议 | 消息格式、编码、版本协商、顺序、超时、重试、幂等性及未知消息处理。 |
| ModxxxTool 命令行与配置 | 参数和配置的含义、适用的默认值及优先级、退出码、标准输出和标准错误、其他工具读取的格式及迁移规则。 |
| Hook、Event、蓝图与异步工作 | 调用与回调线程、分发顺序、重入、取消、续调、完成通知及失败语义。 |
| 安全 | 输入的信任假设、所需授权、校验位置、隔离假设及安全失败行为。 |

边界契约变更时，必须同步更新权威文档，按项目兼容性政策审查和验证，并按需实施迁移或版本管理。操作开始后仍可能失败时，说明哪些副作用可能已经生效、哪些状态会回滚，以及能否安全重试。

#### 语义化注释标签

需要检索重要约束、临时变更或技术债务时，应在普通实现注释中使用大写标签，并在标签后说明原因或具体待办事项。

| 标签 | 用途 |
| --- | --- |
| `NOTE` | 代码未直接表达的重要上下文。 |
| `RATIONALE` | 决策及取舍理由。 |
| `TODO` | 明确的待办事项。 |
| `FIXME` | 已知缺陷或错误行为。 |
| `HACK` | 实现中的临时折中。 |
| `WORKAROUND` | 针对外部缺陷的临时规避措施。 |
| `WARNING` | 调用或修改时的重要风险。 |
| `INVARIANT` | 必须始终满足的条件。 |
| `SAFETY` | 内存、类型或资源安全的前置条件及正确性依据。 |
| `SECURITY` | 安全约束或信任边界。 |
| `LOCKING` | 同步、锁的保护范围或锁顺序。 |
| `LIFETIME` | 对象或引用的有效期。 |
| `OWNERSHIP` | 资源所有权及释放责任。 |
| `PERF` | 非显而易见的性能选择或优化依据。 |
| `COMPAT` | 兼容性约束。 |
| `ABI` | 二进制接口约束。 |
| `DEPRECATED` | 废弃理由及迁移路径。 |
| `SEE` | 相关代码、测试或设计文档的引用。 |

~~~text
TAG: explanation
TAG(issue-reference): explanation
~~~

长期保留的 `TODO`、`FIXME`、`HACK` 和 `WORKAROUND` 必须关联可追踪的 Issue 或等效任务。引用必须指向真实记录。临时规避须说明原因和移除条件，条件尚未确定时记录待确认事项。`DEPRECATED` 应配合语言的废弃机制使用，有替代接口或迁移路径时须一并说明。项目规定安全报告流程时，按该流程报告漏洞。漏洞详情通过受限渠道追踪。

#### 注释示例

示例中的名称和 Issue 编号为演示占位。

**公共插件接口**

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

**锁约束与重入**

~~~cpp
// LOCKING: Release the registry lock before invoking callbacks.
// A callback may re-enter the registry and acquire the same lock.
InvokePluginCallback(Plugin);
~~~

**ABI 兼容性**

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

**临时规避措施**

~~~cpp
// WORKAROUND(#1234): Runtime 2.x may emit duplicate shutdown events.
// Remove after support for Runtime 2.x ends.
if (bShutdownStarted)
{
	return;
}
~~~

**失败路径的设计依据**

~~~cpp
// RATIONALE: A plugin may disappear during shutdown. Report a
// recoverable error so the host can finish shutting down.
if (Plugin == nullptr)
{
	return EExampleError::InvalidPlugin;
}
~~~

#### 第三方及自动生成代码

手工注释要求适用于项目自有源码。保留上游文件及适用的法律、许可证和上游要求。生成代码的文档在生成模板、协议定义或其他承载契约的源文件中维护。

#### 代码审查与自动化检查

提交者和审阅者负责本次变更涉及的注释和文档。公共 API 覆盖范围和 Doxygen 格式沿用现有检查。审阅者须结合变更核对注释语义。 [本地检查](#运行本地检查)

- [ ] 新增或变更的公共声明准确、完整地说明了适用契约。
- [ ] 重要的线程、生命周期、安全与兼容性承诺明确且可验证。
- [ ] 注释、实现、测试、示例及相关设计文档相互一致。
- [ ] 长期技术债务和规避措施可追踪。规避措施说明了移除条件或待确认事项。
- [ ] 注释提供当前且相关的信息，并排除了保密内容。

### 运行性能与安全

Tick、网络回调及其他高频路径不能执行阻塞 I/O。为分配、工作量、队列、超时及重试设置上限。仅重试可安全重复的操作，并在支持时向下游传播取消。保留 UE 复制路径，在所有者关闭前停止回调。高频路径例外须记录成本和上限。

Mod 文件、配置和远端数据均视为不受信任。在对应边界校验限额、路径、身份及授权。凭据和个人数据不得进入产物或日志。敏感操作须先授权并留下不含秘密材料的审计记录。项目控制台命令使用 `ng.` 前缀。

### Python

采用四空格缩进及锁定版本的 Ruff 格式化和导入排序。CI 使用 Python 3.12。打包脚本和 `TestSuite/TestMods/Source/AuthorAssets.py` 也以 Python 3.11 为目标。保持已有入口和测试 ID 稳定。

为新增或变更的公共接口标注准确的输入及结果类型。`Any` 仅用于确实任意的值。使用 PEP 257 文档字符串，以清晰英文记录契约。使用显式导入，通配导入或 Ruff 抑制须说明理由，优先使用标准库。命令入口采用模块入口保护下的 `main()`，明确文本编码，使用上下文管理器关闭资源。命令失败时返回非零状态并在标准错误输出诊断。子进程使用参数序列，在确实需要 Shell 语义时才使用 Shell。 [PEP 8](https://peps.python.org/pep-0008/) · [PEP 257](https://peps.python.org/pep-0257/)

### 版权及文件格式

在首个允许注释的位置使用 `Copyright (c) <首次发布日期的年份> Nelaric Contributors`。必要的 shebang 或指令保留在第一行。禁止注释的格式以仓库版权声明记录归属。保留许可证文本及第三方声明。

项目 Markdown、C++ 源码与头文件、UE C# 和根许可证使用 UTF-8 BOM 与 CRLF。C++ 和 UE C# 使用宽度为四的 Tab。Python、JSON、YAML、INI 及工具配置使用无 BOM 的 UTF-8 与 LF。保留文件末尾换行，去掉行尾空白。

## 执行 CI 并验收发行

Development CI 对目标为 `main` 的 PR 候选运行。Code Quality 检查命名、文本、版权、格式、Python、工作流配置及 API 文档。Native Tools 构建并检查 C++ 工具。获授权的引擎作业构建并测试 Windows 和 Linux x64 Editor，以及 Windows 和 Linux x64、ARM64 Game。Game 作业完成前，匹配的 Editor 作业先发布已校验的前置产物。macOS 作业暂停。main 规则集对确切候选要求 **Code Quality** 和 **Development Result**。

配置 `development-engine` 环境以允许已授权的 PR 合并引用与部署。`UMFCI_READ_TOKEN` 仅有私有引擎 SDK 发行的读权限。验证 fork 时先审查确切的合并候选及其工作流和构建脚本。在可信签出中使用已登录且有 Maintain 或 Admin 权限的 GitHub CLI。

~~~text
python Scripts/CI/approve_development.py <PR-number> <reviewed-merge-SHA>
~~~

候选 SHA 变化时重新审查。发行时记录已测试的引擎、平台、配置和结果。用实际暂存游戏和作者 SDK 验证目标的包加载、World 行为和清理。分别验证每种已发布组合的后端和渲染环境。Development CI 的 Development 目标和预构建的 Pak 夹具覆盖各自组合。

## API 文档

将 Doxygen 1.18.0 加入 `PATH`，从仓库根目录用 Python 3.12 执行下列命令，打开 `.tools/api-docs/html/index.html`。默认生成将 Doxygen 警告视为错误。查阅其他框架版本时，从确切的提交或标签重新生成。

~~~sh
python Scripts/run_doxygen.py
~~~

API Pages 使用发布模式（`python Scripts/run_doxygen.py --publish`）。在 `API_PAGES_ENABLED=true` 时，GitHub Actions 可由 `main` 推送或手动运行触发生成和部署。项目使用 GitHub Actions 作为 Pages 来源。组织站点 `Nelaric/nelaric.github.io` 管理 `docs.nelaric.com`，项目通过仓库路径继承域名。项目端自定义域名留空。

首次配置组织站点时，在组织站点仓库的默认分支根目录发布 `Setup/OrganizationPages/` 中的文件。已有站点须保留无关路由。将 `docs` CNAME 记录指向 `nelaric.github.io`，域名验证后启用 HTTPS。框架项目根路径重定向至 `API/`。 [已发布 API](https://docs.nelaric.com/UnrealModFramework/API/)
