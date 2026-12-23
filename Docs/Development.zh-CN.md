<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Development.md) | 简体中文

# 框架开发指南

这里汇总了框架工具和 TestSuite 的构建方法、本地检查命令以及仓库开发规范。框架面向 UE 5.6.1 及更高版本，本地开发和 Development CI 以 UE 5.6.1 为基线。

[构建](#准备环境并构建) · [TestSuite](#运行-testsuite) · [本地检查](#运行本地检查) · [编码规范](#编码规范) · [CI](#执行-ci-并验收发行) · [API 发布](#api-文档)

## 仓库结构

| 位置 | 职责 |
| --- | --- |
| [ModFramework](../UnrealPlugins/ModFramework/) | `Source/Runtime/` 包含 `ExportMetadata`、`Core/HAL`、`ModAPI` 和 `ModHost/`（按归档准入、环境和执行器拆分）；`Source/Editor/` 负责导出与 UI，`Source/ModFrameworkUHT/` 接入 UHT。 |
| [ModTool](../UnrealPlugins/ModFramework/Tools/Source/README.zh-CN.md) | 声明分析、宿主构建、SDK 生成与打包模板。[命令和产物](Reference/Tools.zh-CN.md) |
| [运行时便捷扩展](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md) | 可选模块 `ModConvenience` 使用现有的运行时接口，负责动态绑定、资产发现、存档接入和联机检查。 |
| [发行扩展](../UnrealPlugins/ModExtensions_Distribution/) | 可选的平台适配、安装管理、配置方案、设置页和发布能力，与核心插件解耦。 |
| [TestSuite](../TestSuite/) · [Scripts](../Scripts/) | UE 集成测试宿主与用例、仓库检查脚本及发行工具。 |
| [Docs](README.zh-CN.md) · [贡献指南](../CONTRIBUTING.zh-CN.md) | 各角色文档、[设计契约](Design.zh-CN.md)以及分支与审阅流程。 |

改动时尽量走通用机制和一致约定，把游戏特有的策略留在宿主侧。改一个导出点可能会牵动生成产物、作者插件、运行时和已有 `.mod` 包，务必顺着整条链路确认影响，让公开 ID、反射名和版本化边界保持兼容，必要时补上迁移方案。

## 准备环境并构建

准备 Python 3.12 和原生 C++20 工具链，在运行 Unreal Editor 的机器上从仓库根目录编译 `ModTool`：

| 构建平台 | 工具链 | 命令 |
| --- | --- | --- |
| Windows x64 | MSVC 和 Windows SDK | `.\UnrealPlugins\ModFramework\Tools\Build.bat` |
| Linux x64 | GNU C++ | `sh UnrealPlugins/ModFramework/Tools/Build.sh` |
| macOS x64 / ARM64 | Xcode 或命令行工具中的 AppleClang | `sh UnrealPlugins/ModFramework/Tools/Build.sh` |

构建脚本使用仓库自带的 CMake 4.4.5 和宿主机 C++20 工具链，把 ModTool 编译到 `UnrealPlugins/ModFramework/Tools/build/ModTool/`；UHT 直接从 `UnrealPlugins/ModFramework/Tools/ThirdParty/libclang/` 读取 libclang 21.1.8 及共用资源头，两项都能离线使用。

用 `ModTool --help` 看命令组、`ModTool <group> --help` 看组内命令、`ModTool <group> <command> --help` 看具名参数。命令行语法错误返回 64，诊断信息走 stderr，方便调用方干净地解析 stdout。

`TestSuite` 通过 `AdditionalPluginDirectories` 指向 `../UnrealPlugins`，直接编译仓库里的 `ModFramework` 和 `ModExtensions_Distribution`。编译前先把 `TestSuite/Plugins/` 下遗留的旧副本删掉（如果手工改过，先备份）。另外因为 UE 5.6 的构建工具只在标准路径发现托管构建插件，仓库里用小工程 `TestSuiteUHT` 注册了同一份导出器。

用对应的 UE 安装构建 `TestSuite`（Windows x64 示例）：

~~~powershell
$engine = "C:/Program Files/Epic Games/UE_5.6"
$project = (Resolve-Path "TestSuite/TestSuite.uproject").Path
$build = Join-Path $engine "Engine/Build/BatchFiles/Build.bat"
& $build TestSuiteEditor Win64 Development "-Project=$project" -Architecture=x64
& $build TestSuite Win64 Development "-Project=$project" -Architecture=x64
~~~

Linux x64 改用 `Engine/Build/BatchFiles/Linux/Build.sh`，Mac x64 或 ARM64 改用 `Engine/Build/BatchFiles/Mac/Build.sh`，传入 `TestSuiteEditor` 或 `TestSuite`、`Linux` 或 `Mac`、`Development`、`-Project=<TestSuite.uproject 绝对路径>` 以及 `-Architecture=x64` 或 `-Architecture=arm64`。见[目标组合](Compatibility.zh-CN.md)。

## 运行 TestSuite

把 `UMF_SDK` 设成包含 `Engine/` 的 UE 安装根目录（Windows 下也能按工程关联自动找引擎）。要跑非默认原生 Development 组合时，另设 `UMF_UBT_PLATFORM`、`UMF_UBT_ARCHITECTURE` 和 `UMF_CONFIGURATION`。在仓库根目录运行对应入口：

~~~sh
python TestSuite/RunEditorTest.py
python TestSuite/RunGameTest.py
~~~

两个脚本都无需传参，会自动准备好选中用例需要的输入。断言失败、用例发现出错或前置条件缺失都会返回非零状态码，看输出的用例 ID 和日志就能区分原因。

macOS 和 iOS 只跑适用的 `RegressionTests` 和平台专属用例。放在 `TestScripts/Apple/`、`TestScripts/Mac/` 或 `TestScripts/IOS/` 下的用例（含回归用例）会分别限定为双 Apple 平台、仅 macOS 或仅 iOS——只有必须在该平台测的行为才放进这些目录，对应的 Unreal Automation 注册也要加同样的平台条件。

### 准备打包后的 Game 夹具

Game 包用例需要配套的 Cooked Game Stage 以及 `ModA`、`ModB`、`ModC` 包。`.github/test-mod-release.json` 锁定了公开的 `Nelaric/UMFCITestMod` 夹具发行（含 Windows 和 Linux 的 Development Pak 夹具）。下面这条命令会校验清单、目标和哈希，并把 Windows x64 夹具装进干净目录（Linux 换 `linux-x64`；安装脚本也认 `windows-arm64` 和 `linux-arm64`，不过它们不在 UMF 当前的 Game 目标表里）：

~~~text
python -c "import json, sys; from pathlib import Path; sys.path.insert(0, str(Path('Scripts/CI').resolve())); from test_mod_release import install_release; install_release(json.loads(Path('.github/test-mod-release.json').read_text(encoding='utf-8')), 'windows-x64', Path('TestSuite/TestMods/Packages/Pak'))"
~~~

默认夹具根目录是 `TestSuite/TestMods/Packages`。如果里面已经装了别的夹具，换个新父目录安装并把 `UMF_TEST_PACKAGING_ROOT` 指过去。在 `Pak/` 下，运行器要求有 `Hosts/<UBT 平台>/<架构>/Stage/`、同级的 `AssetRegistry.bin`，以及 `PrebuiltMods/` 里的夹具包和 `Assets.json`。夹具源码放在 `TestSuite/TestMods/Source/`；重做替代夹具发行时，需用匹配的暂存游戏并走发行方的打包与签名流程。

### 新增或修改用例

把 Python 入口放进测试模块的 `Common/TestScripts/`、`Editor/TestScripts/` 或 `Game/TestScripts/`（`Common` 在两边都跑），用例 ID 由模块、分类和相对路径拼成。公共 C++ 和 Python 工具放到 TestSuite 的 `Common` 或 `Infrastructure`。断言尽量对着可观察行为和准确拒绝原因写。TestSuite 之外的 Python 单测用 `unittest` 和 `test_*.py`，引入新测试框架需要维护者批准。

### 验证 WASM SDK 变更

先编宿主，再生成匹配 Editor 的 SDK，拿这次构建的回执跑对应的生成、打包和宿主用例。检查 `Native/Include/SDK/Public/`、公开别名和 `ModWasmTypes.json`，用随包编译器编译客体代码，在匹配的 Game 目标里跑通一个纯 WASM 包以及受影响的混合包，并把过期夹具用新 SDK 重打一遍。分别记录编译器、Editor、Game、Cook、准入和清理的验证范围。

### 验证蓝图行为父类

用同一份导出同时构建宿主和作者 SDK，在匹配的 UE Editor 里打开作者工程。选一个导出的行为父类，编一个在 Hook 或 Event 覆写里对 **Self** 调公开 API 的蓝图，连同扩展清单一起打包。确认每个作者 SDK 类型头文件都定义了自己的类并包含父类头，在带游戏源头文件的工程里编译宿主 SDK。最后在游戏里对匹配源对象触发操作、确认不匹配的源对象会跳过继承覆写；测 `On` 覆写时，验证 **Next Mod Hook** 调用一次的行为以及漏调、重调是否按续调规则报错。记下实际测过的工程、UE 目标以及 Cook 和加载路径。

## 运行本地检查

在仓库根目录运行与本次改动相关的命令。格式检查依赖 Python 3.12、clang-format 18.1.8、Ruff 0.11.13 和 .NET SDK 10（`dotnet tool restore` 会按仓库清单装 CSharpier 1.3.0）。下面两项公共 API 检查不用编 UE 就能跑：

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

`check_text.py` 验编码和换行，`check_format.py` 验 C++、UE C# 和 Python 格式，Ruff 查 Python 导入和 lint，两项 API 检查校验头文件覆盖、消费者区段和 Doxygen 风格。输入改过时用[生成命令](#api-文档)重生成参考文档，并在 PR 里写清实际跑了哪些检查和结果。

## 编码规范

同时遵守项目规范和 Epic C++ 规范。两者有冲突时指出具体条款；项目例外需要维护者批准并说明原因、范围和替代方案，Epic 的基础要求仍照常生效。[Epic C++ 编码规范](https://dev.epicgames.com/documentation/unreal-engine/epic-cplusplus-coding-standard-for-unreal-engine)

### C++ 与模块边界

- 项目自有的非反射接口和类型放进 `Mod::`；反射类型留在全局作用域并保留 UE 前缀（全局名可按需加 `Nelaric`，`Mod::` 内省略），注意避免命名冲突。
- 所有项目自有 `UCLASS`（含私有、Editor 和测试类）一律显式写 `MinimalAPI`，不要在反射类声明上加类级 `*_API` 宏，只按需导出跨模块用到的单个非内联成员，并把受支持的流程开放给蓝图。
- 公共头文件必须能独立包含；实现头、具体平台适配和第三方 SDK 放到私有或可选模块。`.Build.cs` 里只有公共头真正用到的才列进公共依赖。Runtime 不得依赖 Editor 或游戏专属模块，禁止循环依赖；新增模块要写明职责、依赖和支持目标。
- 引擎边界用 UE 类型，已有二进制边界守住既定 C ABI 类型、布局和所有权，WASM 边界统一使用 [ModWasmProtocol.h](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModWASM/Public/ModWasmProtocol.h) 的版本化传输类型、有界缓冲区和不透明句柄。优先用类型化常量和窄接口，新增宏要说明理由并按 Epic 命名。C++ 用 clang-format，UE C# 用 CSharpier。

### 可读性

变量按实际用途命名，业务逻辑按执行顺序写。嵌套表达式需要读者倒推顺序时，把中间值拆出来起好名字。兼容性规则直接写明，选用最能表达意图的语言特性。

### 公共 API、失败与 Doxygen

把所有权、调用与回调线程、作用域和关闭清理约定写清楚。公共异步接口默认在 Game Thread 回调，提供取消句柄和工作量上限，带终态回调时保证只触发一次，并写清任务已提交后取消的语义，确保异步和清理期间的对象生命周期安全。非法外部输入、不兼容和 I/O 失败返回稳定的结构化错误，断言只用来守内部不变量。涉及公共 API、包格式或 ABI 版本变动及可观察副作用时要主动说明。

面向调用方的公开入口放在类开头和反射宏之后的第一个 `public:` 区段；需要暴露的框架集成或 Unreal 生命周期方法紧跟着放进第二个 `public:` 区段，中间不要插其他访问说明符；实现细节一律 `private` 或 `protected`。框架集成约定本身不等于授权。

公共声明按契约与 Doxygen 规范编写：[头文件注释规范](CodingStandards/HeaderDocumentation.zh-CN.md) · [接口契约与检查责任规范](CodingStandards/ValidationResponsibility.zh-CN.md) · [源代码注释规范](#源代码注释规范)。

### 源代码注释规范

[完整建议稿](Development/SourceComments.zh-CN.md)规定了 L0–L5 分层、强制契约、语义标签、ABI 与并发示例、例外和审阅细则。权威契约写在声明处，不直观的实现原因就近注释。

### 文档约定

- 以[文档首页](README.zh-CN.md)为总入口：操作流程写进指南，公共配置与命令行集中在参考页，内部机制写进[设计文档](Design.zh-CN.md)。写操作时讲清归属、前提、输入、结果和失败路径。
- 英文 `.md` 和简体中文 `.zh-CN.md` 成对维护，保留公开标识符、代码和文件名，同语言间优先用相对链接，教程示例要注明依赖真实游戏导出并标明示意性质。
- `Docs/API` 和 `Docs/CodingStandards` 会交给 Doxygen 处理，指向这两个目录之外的仓库文档必须用 GitHub 绝对链接。两份 SDK README 要能独立阅读，里面的本地链接在分发插件里也要能打开。

### 运行性能与安全

Tick、网络回调和其他高频路径禁止阻塞 I/O。给内存分配、单次工作量、队列、超时和重试都设上限，只重试幂等安全的操作，并在支持时向下游传播取消。保持 UE 网络复制语义，在所有者销毁前停掉回调；高频路径的例外必须注明开销与上限。

Mod 文件、配置和远端数据默认都不可信，在边界把限额、路径、身份和授权验完。凭据和个人数据禁止落进产物或日志；敏感操作先鉴权再记不含秘密信息的审计日志。项目控制台命令统一加 `ng.` 前缀。

### Python

采用 4 空格缩进，配合锁定版本的 Ruff 做格式化和导入排序。CI 用 Python 3.12，打包脚本和 `TestSuite/TestMods/Source/AuthorAssets.py` 同时兼容 Python 3.11。保持已有入口和测试 ID 稳定。

新增或改动的公共接口要补全准确的输入与返回值类型注解（确实任意时才用 `Any`），用清晰英文写 PEP 257 文档字符串。优先用标准库和显式导入，通配导入或 Ruff 忽略注释须写明理由。脚本入口放在 `main()` 保护块里，显式指定文本编码，用上下文管理器管理资源，出错时非零退出并在 stderr 打诊断，子进程传参数列表（确实需要 Shell 语义时才开 Shell）。[PEP 8](https://peps.python.org/pep-0008/) · [PEP 257](https://peps.python.org/pep-0257/)

### 版权及文件格式

在文件第一个合法注释位写 `Copyright (c) <首次发布年份> Nelaric Contributors`（必须放首行的 shebang 或指令保持第一行；不支持注释的格式靠仓库声明记录），并保留许可证与第三方署名。

项目里的 Markdown、C++ 源码与头文件、UE C# 和根许可证用 UTF-8 with BOM + CRLF（C++ 和 UE C# 用 4 宽度 Tab）；Python、JSON、YAML、INI 和工具配置用无 BOM UTF-8 + LF。文件末尾留换行，不要带行尾空格。

## 执行 CI 并验收发行

向 `main` 提的 PR 会由 CI 检查命名、格式、Python 代码、工作流配置、API 文档和原生工具。请在仓库 **Settings → Actions → General** 开启 **Require approval for all external contributors**，GitHub 会按 PR 作者和触发者决定哪些运行需要审批（仓库和组织成员可能免审）。

看到 PR 显示 **Awaiting approval** 时，先去 **Files changed** 审一遍改动（重点看工作流、构建脚本和测试），再去 **Merge status** 点 **Approve workflows to run**。获批前 GitHub 会暂停整条工作流；有新提交推上来后要重新审查再批准，合并前照常走代码审查。

在 PR 的 **Checks** 标签页里，Quality、Native Tools、三个 Editor 和五个 Game 作业都在同一次 **CI** 运行里展示（内部、fork 和 Dependabot PR 都一样）。必需检查 **CI Result** 要求当前合并候选的全部矩阵都过；如果 `main` 前进了，同步一下 PR 分支生成新候选。

**SDK Access** 单独在 `main` 上跑，只发加密后的 SDK 资源。各平台 runner 启动后分别发起申请，辅助工作流核对运行、重跑次数、作业和合并候选，然后拿该作业的公钥把安装文件和临时下载链接加密回去；客户端校验来源和摘要并在构建前删掉临时私钥，重跑会重新申请。如果 SDK 下载或解压失败，去对应作业的 **Receive SDK** 步骤和 Actions 里的 **SDK Access** 运行记录排查。

`development-engine` 环境只开放给 `main` 分支，里面存对私有 SDK 仓库只读的 `UMFCI_READ_TOKEN`。辅助工作流绝不能执行 PR 代码；由于获批构建可以读到已安装的 SDK，审查时要留意改动怎么用 SDK、上传了什么产物，禁止打印签名链接或上传 SDK、私钥和解密清单。

正式发行时记下测试过的引擎、平台、配置和结果，用真实的暂存游戏和作者 SDK 跑通包加载、World 行为和清理，每种要发布的后端和渲染组合都要测过。Development CI 的 Development 目标和预构建 Pak 夹具只覆盖它们自己那几组。

## API 文档

把 Doxygen 1.18.0 加到 `PATH`，在仓库根目录用 Python 3.12 跑下面这条命令，然后打开 `.tools/api-docs/html/index.html`。默认模式下 Doxygen 警告会直接报错；要看其他版本的文档，切到对应提交或标签重生成即可：

~~~sh
python Scripts/run_doxygen.py
~~~

API Pages 用发布模式（`python Scripts/run_doxygen.py --publish`）构建，当 `API_PAGES_ENABLED=true` 时，往 `main` 推送或手动触发 GitHub Actions 就会自动构建部署（Pages 来源选 GitHub Actions）。`docs.nelaric.com` 归组织站点 `Nelaric/nelaric.github.io` 管理，本项目通过仓库路径继承该域名，仓库自己的自定义域名留空即可。

首次配组织站点时，把 `Setup/OrganizationPages/` 发布到组织站点仓库默认分支根目录（注意别动已有无关路由），把 `docs` 的 CNAME 指到 `nelaric.github.io`，域名验证通过后打开 HTTPS。本项目根路径会自动跳到 `API/`。[已发布 API](https://docs.nelaric.com/UnrealModFramework/API/)
