<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Development.md) | 简体中文

# 框架开发指南

构建框架工具和 TestSuite，执行受影响目标的检查，并遵循下列项目规则。框架面向 UE 5.6.1 及更高版本。本地开发与 Development CI 以 UE 5.6.1 为基线。

## 准备环境并构建

使用 Python 3.12 和原生 C++20 工具链。在运行编辑器的计算机上，从仓库根目录构建 ModTool。

| 构建平台 | 工具链 | 命令 |
| --- | --- | --- |
| Windows x64 | MSVC 和 Windows SDK | `.\UnrealPlugins\ModFramework\Tools\Build.bat` |
| Linux x64 | GNU C++ | `sh UnrealPlugins/ModFramework/Tools/Build.sh` |
| macOS x64 / ARM64 | Xcode 或命令行工具中的 AppleClang | `sh UnrealPlugins/ModFramework/Tools/Build.sh` |

构建脚本使用仓库内的 CMake 4.4.5 命令行程序和宿主机的 C++20 工具链，将 ModTool 构建到 `UnrealPlugins/ModFramework/Tools/build/ModTool/`。UHT 直接使用 `UnrealPlugins/ModFramework/Tools/ThirdParty/libclang/` 下的 libclang 21.1.8 和共用资源头。两项依赖均可离线使用。

用 `ModTool --help` 查看命令组，用 `ModTool <group> --help` 查看组内的公开命令。运行 `ModTool <group> <command> --help` 可查看对应命令的具名参数。命令行语法错误返回状态码 64。诊断写入标准错误，调用方可从标准输出读取结果。

TestSuite 通过 `AdditionalPluginDirectories` 搜索 `../UnrealPlugins`，直接编译仓库中的 ModFramework 和 ModExtensions_Distribution。构建前请移除 `TestSuite/Plugins/` 下两个插件的旧安装副本。如有手工修改，请先保留自己的改动。UE 5.6 的构建工具仅在标准路径发现托管构建插件，因此工程通过 `TestSuiteUHT` 注册同一份导出器。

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

macOS 和 iOS 仅执行适用的 `RegressionTests` 及平台专属用例。在 `TestScripts/` 下直接使用 `Apple/`、`Mac/` 或 `IOS/` 子目录，分别限定为两个 Apple 平台、仅 macOS 或仅 iOS，回归用例也遵循此约定。只有必须在对应平台验证的行为才使用这些目录，并为对应的 Unreal Automation 注册设置相同的平台条件。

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

### 可读性

按数据的实际用途命名，按执行顺序呈现业务步骤。嵌套表达式需要读者反推顺序时，给中间结果命名。明确表达兼容性规则，选择能直接体现意图的语言特性。

### 公共 API、失败与 Doxygen

明确所有权、调用与回调线程、作用域及关闭行为。公共异步操作默认在 Game Thread 回调。提供取消句柄和有界工作，存在相应回调时只执行一次终态回调。说明工作提交后的取消语义。在异步执行和清理期间保障对象生命周期。无效输入、不兼容及 I/O 失败返回稳定的结构化错误。断言保护内部不变量。报告公共 API、包和 ABI 版本变化及可观察的副作用。

消费者入口放在类开头及反射宏之后的首个 `public:` 区段。需要暴露框架集成或 Unreal 生命周期方法时，放入紧随其后的 `public:` 区段，两个区段之间不加其他访问说明符。实现细节设为私有或受保护。框架内部接入约定不授予权限。

公共声明应遵守适用的契约及 Doxygen 格式要求。 [头文件注释规范](CodingStandards/HeaderDocumentation.zh-CN.md) · [接口契约与检查责任规范](CodingStandards/ValidationResponsibility.zh-CN.md) · [源代码注释规范](#源代码注释规范)

### 源代码注释规范

**Source Code Commenting Standard**

**文档状态：** 建议稿

**适用范围：** 项目自有源代码、公共接口、可执行程序、共享库、插件及其配套技术文档。

---

#### 1. 目的与规范等级

本规范旨在降低大型代码库的理解、修改、审查和协作成本，使开发者无需阅读全部实现即可理解模块职责、接口契约、设计原因及潜在风险，并减少因错误假设导致的缺陷、兼容性破坏和安全问题。

| 等级 | 定义 |
| --- | --- |
| MUST（必须） | 原则上不得违反。确需例外时，须说明原因并经相关模块维护者批准。 |
| SHOULD（应当） | 默认遵守。存在合理技术原因时允许调整。 |
| MAY（可以） | 根据实际需要选择使用。 |

C 和 C++ 头文件遵循子规范的声明文档覆盖率要求。实现文件按需注释，质量以准确性、必要性、可维护性及对正确使用和修改代码的帮助为准。 [头文件注释规范](CodingStandards/HeaderDocumentation.zh-CN.md)

#### 2. 通用原则

##### 2.1 准确性

注释必须准确反映代码的实际行为、有效契约或明确标识的设计意图，不得误导读者。

##### 2.2 信息价值

注释应当优先解释读者仅凭代码难以判断的信息。

- Why（为什么采用当前实现）。
- Contract（接口提供何种保证）。
- Constraints（存在哪些隐含约束）。
- Invariants（哪些条件必须始终成立）。
- Risks（修改代码可能产生哪些风险）。

注释不应机械复述代码已经明确表达的行为。

##### 2.3 代码优先

可通过清晰命名、合理抽象、类型系统、断言、静态检查或测试表达的内容，应当优先通过这些机制表达。

注释不能替代必要的安全检查或测试。

##### 2.4 就近维护

注释必须放置在与其描述对象直接相关的位置。

跨文件或跨模块的设计说明应当集中维护，并在相关代码处引用。

##### 2.5 同步更新

修改代码导致原有注释、接口文档、架构说明或示例失效时，必须在同一变更中同步更新或删除相关内容。

##### 2.6 避免冗余

已废弃、错误、重复、无法提供有效信息的注释应当及时清理。

不得长期保留已注释掉的无用代码。

#### 3. 语言与书写格式

- 面向国际开源社区，项目自有源码中的注释、公共 API 文档及主要开发者文档统一采用英文。确需引用原始文本或维护本地化文档时可以保留其他语言。
- 必须遵循对应编程语言和模块的既有注释语法、格式化及文档生成约定。
- 使用准确、简洁、客观的技术表达，统一术语，明确行为主体。
- 避免含糊措辞、无意义分隔线及装饰性注释。
- 单行注释适用于简短说明。多行或文档注释适用于复杂契约。
- 注释长度应遵守项目格式化规范。链接、命令等必要内容可在对应格式允许时例外。
- 不得在注释中存放密钥、密码、访问令牌、个人敏感信息或其他不应公开的内容。
- 不得使用真实秘密作为示例值。

#### 4. 分层注释与文档要求

项目采用六级分层注释与文档体系。C 和 C++ 头文件在 L2–L4 的强制覆盖范围由头文件注释规范规定。

| 层级 | 对象 | 要求 |
| --- | --- | --- |
| L0 | 项目架构 | 必须说明可执行程序、核心库、插件、进程及其相互关系，并记录关键架构决策。 |
| L1 | 子系统与模块 | 重要模块必须说明职责、非职责、入口、依赖、生命周期及关键约束。 |
| L2 | 源文件 | 头文件按子规范提供文件级文档。职责不明显、涉及特殊平台、协议或复杂机制的实现文件必须说明定位。简单实现文件按需注释。 |
| L3 | 类、接口、数据结构 | 公共类型、插件 SDK 类型及关键内部抽象必须说明职责和适用契约。 |
| L4 | 函数、方法 | 公共 API、跨边界接口及具有非显而易见行为的内部函数必须具备相应契约说明。 |
| L5 | 局部实现 | 复杂算法、特殊处理及重要约束无法由代码直接表达时，必须在相关实现附近说明。 |

##### 4.1 架构与模块文档（L0–L1）

项目必须维护架构总览。重要子系统必须具有可发现的模块文档，例如模块目录中的 `README.md`。 [框架设计](Design.zh-CN.md)

模块文档按实际情况说明相关信息。

- Responsibilities（模块职责）。
- Non-Responsibilities（非职责范围）。
- Entry Points（主要入口）。
- Dependencies（依赖关系及依赖方向）。
- Data Flow（数据流向）。
- Lifecycle（生命周期）。
- Threading Model（并发与线程模型）。
- Ownership（资源所有权）。
- Invariants（关键不变量）。
- Failure Handling（错误处理与恢复机制）。
- Related Documents（相关技术文档）。

重要架构决策应以 ADR 记录，包括背景、决策、原因及影响。

跨进程、跨语言、跨动态库及插件共享的规范应以一处权威文档或接口声明为准。其他位置应引用该来源，不应重复维护完整契约。

##### 4.2 文件级注释（L2）

必要的文件头应概述文件职责、重要限制及相关模块或设计文档。

C 和 C++ 头文件遵守子规范规定的 Doxygen 文件头格式。 [头文件注释规范](CodingStandards/HeaderDocumentation.zh-CN.md)

许可证声明必须遵守项目的实际许可证与版权政策。如项目采用 SPDX，应填写真实标识。

不得自行套用示例许可证。

作者列表、修改历史和最后修改日期不应在普通文件头重复维护，依法或许可证要求保留的信息除外。 [版权及文件格式](#版权及文件格式)

##### 4.3 类型、函数与接口注释（L3–L4）

公共接口文档必须让调用者在不阅读实现的情况下理解可观察行为及正确使用方式。

文档应置于调用者可见的权威声明处。实现处仅补充实现原因和局部约束。对消费者入口、蓝图入口、类型、值以及消费者或派生类型依赖的声明，在声明处用英文记录。

以下内容在适用时必须明确。不适用或已由类型系统和公开契约充分表达的内容不必机械重复。

| 契约 | 必须说明的内容（适用时） |
| --- | --- |
| 行为与参数 | 功能、输入范围、单位、编码、空值及特殊值语义。 |
| 返回与错误 | 返回值语义、异常或错误码、部分成功、失败后的状态及恢复方式。 |
| 前置与后置条件 | 调用前必须满足的条件、调用完成后保证的状态。 |
| 所有权与生命周期 | 分配与释放责任、借用关系、有效期、句柄失效条件。 |
| 并发与重入 | 线程安全性、线程亲和性、锁要求、回调线程、阻塞及重入限制。 |
| 副作用与状态 | 外部 I/O、全局状态、事件、资源消耗及状态转换。 |
| 复杂度与时序 | 对调用者有实质影响的复杂度、超时、取消、顺序或性能保证。 |
| 兼容性与安全 | API、ABI 或协议稳定性、废弃迁移、信任边界和安全前置条件。 |

文档格式应使用语言原生工具或项目选定的工具，例如 C/C++ 的 Doxygen 或 Python 的 PEP 257 文档字符串。

C 和 C++ 声明的 Doxygen 格式及必填字段遵循头文件注释规范。 [头文件注释规范](CodingStandards/HeaderDocumentation.zh-CN.md)

仅在实现文件中定义、含义明确的简单内部访问器可由名称表达。

##### 4.4 局部实现注释（L5）

下列场景中的非显而易见信息必须记录在相关代码附近。头文件中的内联函数和模板实现也适用。

- 复杂算法的关键推理。
- 特殊分支和边界条件。
- 同步机制与锁顺序。
- 内存或资源安全依据。
- 平台兼容处理。
- 临时规避方案。
- 有实质影响的性能优化。

若解释较长，可以在代码中简述并引用更完整的设计文档、测试或基准测试。

#### 5. 跨边界与插件接口的特殊要求

多个可执行程序和独立发布的插件之间存在更高的兼容性与生命周期风险。

相关权威接口文档必须覆盖下列适用内容。

| 边界 | 必须明确的内容 |
| --- | --- |
| 插件生命周期 | 加载、初始化、运行、停止及卸载顺序，以及活动调用、回调、后台任务与卸载之间的约束。 |
| API / ABI | 版本、稳定性承诺、调用约定、数据布局、扩展规则及兼容性策略。 |
| 跨模块资源 | 分配与释放方、释放函数、句柄有效期、错误传播规则及异常在所属模块的处理规则。 |
| IPC / 网络协议 | 消息格式、版本协商、编码、顺序、超时、重试、幂等性及未知消息处理。 |
| CLI 与配置 | 参数和配置含义、配置默认值及优先级、退出码、输出约定及迁移规则。 |
| 事件与异步任务 | 调用线程、事件顺序、重入、取消、完成通知与失败处理。 |
| 安全边界 | 输入信任级别、权限要求、验证位置、隔离假设及安全失败行为。 |

影响上述契约的变更必须同步修改权威文档，并按项目兼容性政策执行审查、测试及必要的迁移或版本管理。

注释本身不能作为兼容性或安全性的唯一保证。

#### 6. 语义化注释标签

对重要实现约束、临时变更和技术债务，应使用统一的大写标签。

标签为项目内部约定，不要求所有语言的文档工具原生识别。

| 标签 | 用途 |
| --- | --- |
| `NOTE:` | 非显而易见的补充信息。 |
| `RATIONALE:` | 设计决策及取舍原因。 |
| `TODO:` | 尚未完成的明确工作。 |
| `FIXME:` | 已知缺陷或错误行为。 |
| `HACK:` | 临时采用的不理想实现。 |
| `WORKAROUND:` | 外部缺陷的规避方案。 |
| `WARNING:` | 调用或修改时的重要风险。 |
| `INVARIANT:` | 必须保持成立的不变量。 |
| `SAFETY:` | 安全前置条件及正确性依据。 |
| `SECURITY:` | 安全约束及信任边界。 |
| `LOCKING:` | 同步约束、锁保护范围与锁顺序。 |
| `LIFETIME:` | 对象生命周期及有效期。 |
| `OWNERSHIP:` | 资源所有权。 |
| `PERF:` | 非显而易见的性能设计或优化依据。 |
| `COMPAT:` | 兼容性约束。 |
| `ABI:` | 二进制接口限制。 |
| `DEPRECATED:` | 废弃原因与迁移途径。 |
| `SEE:` | 相关代码、测试或设计文档。 |

##### 6.1 标签管理

标签应按实际语义选用，不得用标签替代说明。

长期保留的 `TODO`、`FIXME`、`HACK` 和 `WORKAROUND` 必须关联可追踪的 Issue 或等效任务记录。

临时规避还须说明原因及可移除条件。如果尚不确定，应记录待确认事项。

`DEPRECATED` 应与语言原生废弃机制配合使用，并说明替代接口或迁移方案（若存在）。

安全问题应使用项目规定的安全报告与受限追踪流程。

##### 6.2 标签格式

~~~text
TAG: explanation

TAG(issue-reference): explanation
~~~

Issue 编号、文档路径等必须指向实际存在的记录。

以下示例中的名称和编号均为演示占位。

#### 7. 注释示例

以下使用 C/C++ 语法说明规范，其他语言采用其对应的文档及注释形式。

##### 7.1 公共插件接口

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

##### 7.2 并发约束与设计原因

~~~cpp
// LOCKING:
// Do not hold the registry mutex across plugin callbacks.
// Callbacks may re-enter the registry and deadlock.

InvokePluginCallback(Plugin);
~~~

##### 7.3 ABI 布局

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

##### 7.4 临时规避

~~~cpp
// WORKAROUND(#1234):
// Runtime 2.x may emit duplicate shutdown events.
// Remove when support for Runtime 2.x is dropped.

if (bShutdownStarted)
{
	return;
}
~~~

##### 7.5 避免复述代码

**不推荐**

~~~cpp
// Check whether the plugin is null.
if (Plugin == nullptr)
{
	return Error::InvalidPlugin;
}
~~~

**推荐（仅在所述行为确实符合系统设计时）**

~~~cpp
// A plugin may become unavailable during shutdown.
// Report a recoverable error so the host can continue shutting down.

if (Plugin == nullptr)
{
	return Error::InvalidPlugin;
}
~~~

#### 8. 禁止与例外

##### 8.1 禁止事项

以下类型的注释不得提交。

- 已知错误或与代码实际行为不一致的注释。
- 单纯为了提高注释覆盖率而添加的重复注释。
- 没有上下文的长期技术债务标记。
- 与实际行为不一致的安全或兼容性承诺。
- 掩盖未修复安全缺陷的注释。
- 为绕过审查而标注的未经验证的安全性、线程安全性等结论。

##### 8.2 第三方及自动生成代码

第三方依赖和自动生成代码原则上不适用本规范的手工补注释要求。

不得仅为符合本规范而修改上游源码。

生成代码的文档应优先在生成模板、协议定义或其他源文件中维护。

法定、许可证及上游要求优先适用。

#### 9. 代码审查与自动化检查

##### 9.1 代码审查

提交者必须对新增、修改代码涉及的注释和文档负责。

审查者必须按变更影响检查相关条目。 [本地检查](#运行本地检查)

- [ ] 新增或变更的公共接口是否具备准确、完整的适用契约？
- [ ] 新增或变更的 C 和 C++ 头文件及声明是否符合子规范的适用文档要求？
- [ ] 重要线程、生命周期、安全与兼容性约束是否明确且可验证？
- [ ] 注释、代码、测试、示例及相关架构文档是否一致？
- [ ] 技术债务及临时规避是否可追踪，是否明确移除条件或待确认事项？
- [ ] 是否存在过期、重复、误导性注释或不应公开的信息？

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

CI 对目标为 `main` 的 PR 检查命名、格式、Python 代码、工作流配置、API 文档和原生工具。在 **Settings → Actions → General** 中选择 **Require approval for all external contributors**。GitHub 根据 PR 作者和事件触发者的身份决定哪些运行需要审批。仓库成员和组织成员可能获得豁免。

当 PR 显示 **Awaiting approval** 时，先在 **Files changed** 中审查本次变更，包括工作流、构建脚本和测试。打开 **Merge status**，点击 **Approve workflows to run**。获批前，GitHub 会暂停整个 PR 工作流。出现新提交后，先审查新改动，再批准对应的运行。合并所需的代码审查仍单独进行。

打开 PR 的 **Checks** 标签页，即可在同一次 **CI** 运行里查看 Quality、Native Tools、三个 Editor 和五个 Game 作业。内部、fork 和 Dependabot PR 共用这套流程。必需检查 **CI Result** 要求当前合并候选的全部目标均通过。若 `main` 已更新，请同步 PR 分支以生成新的候选。

**SDK Access** 在 `main` 上独立运行，只提供加密的 SDK 资源。各平台分配到运行器后分别请求资源。辅助工作流核对运行、重跑次数、作业和合并候选，再用对应作业的公钥加密安装文件和临时下载链接。客户端校验来源与文件摘要，在构建前清理临时私钥。重跑时会重新申请资源。若 SDK 安装失败，可在对应作业的 **Receive SDK** 步骤和 Actions 中的 **SDK Access** 运行记录里定位问题。

将 `development-engine` 环境限制为仅允许 `main` 分支访问，在该环境中保存只对私有 SDK 仓库有读取权限的 `UMFCI_READ_TOKEN`。辅助工作流不得执行 PR 代码。获批构建可以读取已安装的 SDK，审查时应关注改动如何使用 SDK 以及上传哪些文件。禁止记录签名链接或上传 SDK、私钥和解密后的清单。

发行时记录已测试的引擎、平台、配置和结果。用实际暂存游戏和作者 SDK 验证目标的包加载、World 行为和清理。分别验证每种已发布组合的后端和渲染环境。Development CI 的 Development 目标和预构建的 Pak 夹具覆盖各自组合。

## API 文档

将 Doxygen 1.18.0 加入 `PATH`，从仓库根目录用 Python 3.12 执行下列命令，打开 `.tools/api-docs/html/index.html`。默认生成将 Doxygen 警告视为错误。查阅其他框架版本时，从确切的提交或标签重新生成。

~~~sh
python Scripts/run_doxygen.py
~~~

API Pages 使用发布模式（`python Scripts/run_doxygen.py --publish`）。在 `API_PAGES_ENABLED=true` 时，GitHub Actions 可由 `main` 推送或手动运行触发生成和部署。项目使用 GitHub Actions 作为 Pages 来源。组织站点 `Nelaric/nelaric.github.io` 管理 `docs.nelaric.com`，项目通过仓库路径继承域名。项目端自定义域名留空。

首次配置组织站点时，在组织站点仓库的默认分支根目录发布 `Setup/OrganizationPages/` 中的文件。已有站点须保留无关路由。将 `docs` CNAME 记录指向 `nelaric.github.io`，域名验证后启用 HTTPS。框架项目根路径重定向至 `API/`。 [已发布 API](https://docs.nelaric.com/UnrealModFramework/API/)
