<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Development.md) | 简体中文

# 框架开发指南

构建框架工具和 TestSuite，执行受影响目标的检查，并遵循下列项目规则。框架面向 UE 5.6.1 及更高版本。本地开发与 Development CI 以 UE 5.6.1 为基线。

[构建](#准备环境并构建) · [TestSuite](#运行-testsuite) · [本地检查](#运行本地检查) · [编码规范](#编码规范) · [CI](#执行-ci-并验收发行) · [API 发布](#api-文档)

## 仓库结构

| 位置 | 职责 |
| --- | --- |
| [ModFramework](../UnrealPlugins/ModFramework/) | `Source/Runtime/` 包括 `ExportMetadata`、`Core/HAL`、`ModAPI` 和 `ModHost/`。后者分开管理归档准入、环境及执行器。`Source/Editor/` 负责导出和界面，`Source/ModFrameworkUHT/` 接入 UHT。 |
| [ModTool](../UnrealPlugins/ModFramework/Tools/Source/README.zh-CN.md) | 声明分析、宿主构建、SDK 生成与打包模板。[命令和产物](Reference/Tools.zh-CN.md) |
| [发行扩展](../UnrealPlugins/ModExtensions_Distribution/) | 可选平台适配、安装管理、配置方案、设置与发布。核心可独立运行。 |
| [TestSuite](../TestSuite/) · [Scripts](../Scripts/) | UE 集成宿主与用例、仓库检查和发行工具。 |
| [Docs](README.zh-CN.md) · [贡献指南](../CONTRIBUTING.zh-CN.md) | 读者指南、[设计契约](Design.zh-CN.md)、分支和审阅流程。 |

优先采用可复用机制和一致约定。游戏专属行为留在宿主。导出变化可能影响生成产物、作者插件、运行时及已有包。沿完整调用链确认影响，保持公开 ID、反射名称和版本化边界兼容，或提供迁移路径。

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

Linux x64 运行 `Engine/Build/BatchFiles/Linux/Build.sh`，Mac x64 或 ARM64 运行 `Engine/Build/BatchFiles/Mac/Build.sh`。传入 `TestSuiteEditor` 或 `TestSuite`、平台 `Linux` 或 `Mac`、`Development`、`-Project=<TestSuite.uproject 的绝对路径>` 及对应的 `-Architecture=x64` 或 `-Architecture=arm64`。[目标组合](Compatibility.zh-CN.md)

## 运行 TestSuite

将 `UMF_SDK` 设置为包含 `Engine/` 的 UE 安装根目录。Windows 也可从工程的引擎关联发现安装。需要非默认原生 Development 组合时，设置 `UMF_UBT_PLATFORM`、`UMF_UBT_ARCHITECTURE` 和 `UMF_CONFIGURATION`。在仓库根目录运行待测目标的入口。

~~~sh
python TestSuite/RunEditorTest.py
python TestSuite/RunGameTest.py
~~~

两个脚本均接受零参数，并准备所选用例的输入。根据报告的用例 ID 和诊断区分断言失败、发现错误或前置条件错误。任一情况都会产生非零退出状态。

macOS 和 iOS 仅执行适用的 `RegressionTests` 及平台专属用例。在 `TestScripts/` 下直接使用 `Apple/`、`Mac/` 或 `IOS/` 子目录，分别限定为两个 Apple 平台、仅 macOS 或仅 iOS，回归用例也遵循此约定。只有必须在对应平台验证的行为才使用这些目录，并为对应的 Unreal Automation 注册设置相同的平台条件。

### 准备打包后的 Game 夹具

Game 包用例使用匹配的 Cooked Game Stage，以及ModA、ModB 和 ModC 包。`.github/test-mod-release.json` 锁定公开的 `Nelaric/UMFCITestMod` 夹具发行。该发行提供 Windows 和 Linux 的 Development Pak 夹具。以下示例校验锁定清单、目标和摘要，并将 Windows x64 夹具安装到新目录。Linux x64 夹具使用 `linux-x64`。安装工具还识别 `windows-arm64` 和 `linux-arm64` 两个夹具名称，它们不在当前 UMF 游戏目标表内。

~~~text
python -c "import json, sys; from pathlib import Path; sys.path.insert(0, str(Path('Scripts/CI').resolve())); from test_mod_release import install_release; install_release(json.loads(Path('.github/test-mod-release.json').read_text(encoding='utf-8')), 'windows-x64', Path('TestSuite/TestMods/Packages/Pak'))"
~~~

默认夹具根目录为 `TestSuite/TestMods/Packages`。已有不同夹具时，指定新的上级目录安装，并将 `UMF_TEST_PACKAGING_ROOT` 设为该上级目录。在 `Pak/` 下，运行器需要 `Hosts/<UBT 平台>/<架构>/Stage/` 及其同级的 `AssetRegistry.bin`，以及 `PrebuiltMods/` 内的夹具包和 `Assets.json`。夹具源码位于 `TestSuite/TestMods/Source/`。生成替代夹具发行时，使用匹配的暂存游戏及发行方的打包格式和签名流程。

### 新增或修改用例

将 Python 入口放在测试模块的 `Common/TestScripts/`、`Editor/TestScripts/` 或 `Game/TestScripts/` 中。`Common` 在两个目标上运行。用例 ID 由模块、分类和相对路径组成。共享 C++ 和 Python 辅助代码放到 TestSuite 的 `Common` 或 `Infrastructure`。断言可观察行为，并按需断言准确的拒绝原因。TestSuite 以外的 Python 单元测试使用 `unittest` 和 `test_*.py`。引入新测试框架需要维护者批准。

### 验证 WASM SDK 变更

先构建宿主，再生成匹配 Editor 的 SDK。用该构建的回执执行相关生成、打包和宿主用例。查看 `Native/Include/SDK/Public/`、公开别名及 `ModWasmTypes.json`。使用随包编译器编译客体代码，在匹配的 Game 目标中验证纯 WASM 包及受影响的混合包。使用该 SDK 重建过期夹具。分别记录编译器、Editor、Game、Cook、准入及清理的覆盖情况。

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
- 面向 UE 的接口使用 UE 类型。已有二进制边界保留发布的 C ABI 类型、布局和所有权。WASM 边界使用 [ModWasmProtocol.h](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModWASM/Public/ModWasmProtocol.h) 中的版本化传输类型、有界缓冲区及不透明句柄。优先用类型化常量及窄接口。新增宏须说明理由并符合 Epic 命名规则。C++ 使用 clang-format，UE C# 使用 CSharpier。

### 可读性

按数据的实际用途命名，按执行顺序呈现业务步骤。嵌套表达式需要读者反推顺序时，给中间结果命名。明确表达兼容性规则，选择能直接体现意图的语言特性。

### 公共 API、失败与 Doxygen

明确所有权、调用与回调线程、作用域及关闭行为。公共异步操作默认在 Game Thread 回调。提供取消句柄和有界工作，存在相应回调时只执行一次终态回调。说明工作提交后的取消语义。在异步执行和清理期间保障对象生命周期。无效输入、不兼容及 I/O 失败返回稳定的结构化错误。断言保护内部不变量。报告公共 API、包和 ABI 版本变化及可观察的副作用。

消费者入口放在类开头及反射宏之后的首个 `public:` 区段。需要暴露框架集成或 Unreal 生命周期方法时，放入紧随其后的 `public:` 区段，两个区段之间不加其他访问说明符。实现细节设为私有或受保护。框架内部接入约定不授予权限。

公共声明应遵守适用的契约及 Doxygen 格式要求。 [头文件注释规范](CodingStandards/HeaderDocumentation.zh-CN.md) · [接口契约与检查责任规范](CodingStandards/ValidationResponsibility.zh-CN.md) · [源代码注释规范](#源代码注释规范)

### 源代码注释规范

[完整建议稿](Development/SourceComments.zh-CN.md)保留 L0–L5 分层、强制契约、语义标签、ABI 与并发示例、例外和审阅要求。权威契约放在声明处，非显而易见的实现原因就近说明。

### 文档约定

- 从[文档首页](README.zh-CN.md)进入。指南说明操作，参考页集中维护共用字段，[设计文档](Design.zh-CN.md)解释内部机制。描述操作时明确归属、前提、输入、结果及失败路径。
- 英文 `.md` 与简体中文 `.zh-CN.md` 成对维护。保留公开标识符、代码和文件名。优先使用同语言相对链接。示例须注明所依赖的游戏导出并标明示意内容。
- `Docs/API` 和 `Docs/CodingStandards` 是 Doxygen 输入。在这些页面中使用 GitHub 绝对地址指向输入之外的文档。两份 SDK README 应可独立使用，本地链接在分发插件中也应可用。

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
