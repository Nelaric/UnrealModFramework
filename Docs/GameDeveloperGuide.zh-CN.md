<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](GameDeveloperGuide.md) | 简体中文

# 游戏开发者指南

启用 ModRuntime、开放玩法能力、生成游戏 SDK，并发布版本匹配的游戏和 Mod 作者套件。UnrealModFramework 面向 UE 5.6.1 及更高版本。使用游戏构建所需的 UE 安装、平台 SDK 和工具链。按作者采用的 Editor 平台、架构和 BuildId 构建作者套件。

## 安装 ModRuntime

获取与构建机器操作系统和架构匹配的发行物。从框架仓库导出时，在仓库根目录运行以下命令。

| 构建平台 | C++20 工具链 | 准备工具 | 导出发行物 |
| --- | --- | --- | --- |
| Windows | MSVC 和 Windows SDK | `.\Setup.bat` | `.\Scripts\GetDevelopmentPlugin.bat` |
| Linux | GNU C++ | `sh Setup.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |
| macOS | Xcode 或命令行工具中的 AppleClang | `sh Setup.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |

Setup 使用 CMake 3.20 或更高版本，并准备 libclang 和匹配的资源头。首次下载依赖需要网络。Release 工具位于 `ModRuntime/Tools/build/<tool>/`。导出命令将可分发插件写入 `ModRuntime/Intermediate/Dist/ModRuntime/`。

将发行物复制到 `<游戏>/Plugins/ModRuntime/`，在 UE C++ 工程的插件设置或 `.uproject` 中启用 `ModRuntime`。打开 Editor 前先构建。若工程已声明导出，使用[宿主构建命令](#构建宿主)。 安装后的原生工具位于插件的 `Tools/build/<tool>/`。执行下文示例时使用工具的完整路径，或将对应目录加入 `PATH`。

## 开放能力并接入玩法

框架默认发现工程模块的导出。要按名称或描述文件路径纳入已启用插件，或排除模块，在 `.uproject` 旁放置 `<工程名>.modexport`。

~~~json
{
  "ExcludeModules": ["GameEditor"],
  "Plugins": ["Combat"]
}
~~~

在 `Config/DefaultGameMod.ini` 的 `[ModExportMetadata]` 节设置游戏专属选项。例如 `+APIPermissions=ScoreWrite` 添加权限选项。为公开能力发布稳定 ID、权限及受支持的签名。C++ 导出标记位于 `ExportMetadata`。直接调用子系统或加载器接口的游戏模块须声明对应的 `ModAPI` 或 `ModLoader` 依赖。

| 导出 | C++ 声明 | 接入方式 |
| --- | --- | --- |
| API | 包含 `ModExportMacros.h` 并用 `MOD_EXPORT_API` 标记公开成员。 | 注册有效提供者。生成后端使用同步 Game Thread 调用及 `ReturnError`。 |
| Hook | 用 `MOD_EXPORT_HOOK()` 标记成员，在 `.cpp` 中类外定义。 | 从真实玩法路径调用。`NoPre`、`NoOn` 和 `NoPost` 分别关闭阶段。关闭全部三个阶段时保留原版操作，并从 SDK 省略该 Hook。 |
| Event | 使用 `MOD_EXPORT_EVENT` 标记受支持 World 类型上的发布入口。需要时用 `HostEndpoint` 命名端点。 | 在事实发生时调用发布入口。选择即时分发或在 World Tick 投递。 |

例如，在有 World 身份的反射 Actor 的公开区段声明下列成员，在 `.cpp` 中定义 `ChangeScore`，使其更新并返回分数，然后从玩法中调用。

~~~cpp
MOD_EXPORT_HOOK()
int32 ChangeScore(int32 Delta);
~~~

蓝图导出时，打开 **蓝图Mod导出**，创建独立声明并设置作用域、签名和权限。在 API 实现图中编写实现。将 **Hook Point** 或 **Publish Event** 接入玩法图，并为 Hook 提供原版逻辑。编译并保存资产。导出只收集已保存资产中接通的 Hook 和 Event。移动或重命名时保留已发布的身份。蓝图实例 API 接受标量输入和标量或空返回值。使用生成 SDK 支持的载荷和操作组合。

### 接入 World 就绪和关闭流程

1. 在 Game Thread 上使用 `UModAPIHostSubsystem::RegisterWorldProvider` 注册各个有效的 World API 提供者，并在所需期间保留注册。
2. 在 World 扩展子系统中定义内容槽、Patch 锚点和权限。开放玩法前以游戏的 World 策略调用 `UModExtensionSubsystem::Prepare`。准备成功并且 `IsReady` 后才允许玩家进入。用 `SetFailureHandler` 处理 World 的终止失败。分别处理包准入和 World 就绪结果。
3. 多人游戏将握手接入连接准入。登录时校验发行及契约身份，Join 前要求客户端确认就绪计划。加载存档时在应用 World 效果前校验发行物与必需 Mod，并提供 Mod 数据和持久引用的迁移。
4. 关闭时调用 `Stop` 停止接收并排空回调，同时清理游戏持有的引用。进入新 World 后重新获取绑定。变更包集合时，在全部 World 排空后调用 `EndExtensionSession`。替换已加载的原生版本时启动新进程。

API 参考提供可用接入入口及签名。 [API 参考](API/README.zh-CN.md)

## 构建宿主

含导出的 Editor 或 Game 目标使用 ModBuildTool（MBT）构建。每次调用只构建一个平台、配置和架构。构建机器须具有匹配的完整 UE 构建环境和目标 SDK。`--engine` 指向 UE 安装，`--project` 指向 `.uproject`，`--target` 使用游戏的 UE 目标名。

~~~text
ModBuildTool build-project-host --engine "C:/UE_5.6/Engine" --project "D:/Game/MyGame.uproject" --target MyGameEditor --platform Win64 --configuration Development --architecture x64
ModBuildTool build-project-host --engine "C:/UE_5.6/Engine" --project "D:/Game/MyGame.uproject" --target MyGame --platform Win64 --configuration Development --architecture x64
~~~

直接用 UBT、IDE 或 Live Coding 构建含导出的工程可能提示需要 MBT。使用新导出前更新 Editor。MBT 在支持的目标上校验生成宿主的链接。独立宿主归档接受匹配的 x64 或 ARM64 COFF、ELF 和薄 Mach-O 编译输入。该路径不支持 LTO、预编译头、Unity Build、C++ Modules 和 Header Units。

UHT 调用 ModHeaderTool（MHT）校验活动 C++ 和已保存蓝图的导出，调用 ModSourceTool（MST）检查源级失败并准备 C++ Hook 源码。在诊断指出的声明或返回位置修正错误。发行物自动定位两项工具和 libclang。替换本地工具可设置 `UMF_MHT_EXECUTABLE` 或 `UMF_MOD_SOURCE_TOOL_EXECUTABLE`。替换 libclang 时，使用 `UMF_MHT_LIBCLANG` 和 `UMF_MHT_CLANG_RESOURCE_DIR` 指定配套库及资源目录。

遇到发现问题时，运行 `ModHeaderTool discover <game.uproject>` 查看选中模块和导出标记。检查声明及选项问题时，运行 `ModHeaderTool scan <game.uproject> <MetadataOptions.json>`。以下命令使用匹配的 Editor，默认将元数据选项写入 `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json`。宿主构建使用生成产物清单。

~~~text
UnrealEditor-Cmd "<game.uproject>" -run=ModExportOptions -unattended
~~~

## 生成并验证游戏 SDK

1. 在匹配的游戏 Editor 中选择 **工具 → 构建 Mod 开发插件**，按提示保存。过期 Editor 可能需要更新和重启。修正无效或变更的输入后重试。已校验 Bundle 位于 `Saved/ModTools/DevelopmentKit/<插件名>/<指纹>`。
2. 如需无界面构建并校验使用生成宿主 SDK 的 Game 链接，提供游戏工程及包括 AutomationTool 的完整 UE 构建工具。

   ~~~text
   ModSDKTool build-development --engine <UE-installation> --project <game.uproject>
   ~~~

3. 若需要显式版本输出，先构建原生 Development Editor 和 SDK 覆盖的 Game 目标，再在游戏的 `.uproject` 所在目录运行 `plan` 和 `build`。固定已发布身份或指定版本时，在 `Config/ModSDK.json` 设置 `pluginName`、`sdkVersion` 或 `nativeNamespace`。插件名或命名空间以字母开头，只用字母、数字或下划线，最多 80 个字符。SDK 版本由三段整数组成。版本化 Bundle 发布到 `Intermediate/ModTools/ModSDKTool/<插件名>/<SDK 版本>`。相同输入可复用已校验的 Bundle，变更输入须使用新版本。

   ~~~text
   ModSDKTool plan
   ModSDKTool build
   ModSDKTool inspect --bundle <bundle-directory>
   ~~~

   制作插件的 **工具 → Mod SDK** 也能为所选游戏工程规划或构建 SDK。可对任一布局的 Bundle 使用 `inspect` 校验，并取得其身份和能力报告。
4. 游戏使用 Bundle 的 `Host/Plugins/<游戏 SDK>/` 变体。准备工作节点时会将其安装到发行构建。在使用匹配 Editor 的干净制作工程中复制 Bundle 的 `Plugins/` 内两个插件并启用，确认导出类型及扩展 ID 可用。开发套件支持编辑。发行方在准备发行套件时绑定构建服务。

为指定 Editor 构建可独立安装的 `ModDevelopmentSDKEditor` 时，在对应平台执行下列命令，传入匹配的 .NET 宿主、AutomationTool 程序集、Editor 模块记录、架构和 MBT。输出为包目录中的制作插件。替换插件要求文件系统支持目录原子发布。游戏 SDK 作为独立插件一同交付。

~~~text
ModSDKTool build-editor --package <plugin-directory> --dotnet <dotnet> --automation-tool <AutomationTool.dll> --editor-modules <UnrealEditor.modules> --architecture <x64-or-arm64> --mbt <ModBuildTool>
~~~

## 选择发行目标和构建环境

| UBT 平台 | 架构 | Cook 平台 | 目标工具链 |
| --- | --- | --- | --- |
| Win64 | x64、arm64 | Windows | MSVC、Windows SDK 和匹配引擎库 |
| Linux | x64 | Linux | UE 选定的 Linux 工具链及 sysroot |
| LinuxArm64 | arm64 | LinuxArm64 | UE 选定的 ARM64 Linux 工具链及 sysroot |
| Mac | x64、arm64 | Mac | 获授权的 Mac、Xcode、Metal 和 macOS SDK |

默认包类型 `all` 要求全部六个目标。`windows-linux` 要求前四个，`macos` 要求两个 Mac 目标。节点键采用 `<UBT 平台>-<架构>`。矩阵不含 ARM64EC，两个 Mac 架构采用独立薄镜像。

各节点需要 Python 3.11 或更高版本、OpenSSH、匹配的框架工具及完整的匹配 UE 安装，包括目标引擎库、UBT、AutomationTool、Turnkey 和 Shader 工具。Turnkey 使用节点获授权的安装源。确认安装包含目标 Game 架构和工具。引擎和平台 SDK 留在获授权的机器上。 [Unreal Engine EULA](https://www.unrealengine.com/eula/unreal) · [UE Linux 工具链要求](https://dev.epicgames.com/documentation/unreal-engine/linux-development-requirements-for-unreal-engine) · [UE macOS 要求](https://dev.epicgames.com/documentation/unreal-engine/macos-development-requirements-for-unreal-engine)

工作节点以 `Pak` 或 `IoStore` 准备 `Development` 或 `Shipping` 发行。独立原生回调要求所选目标全部使用 Pak。在游戏中验证实际发布的组合。

## 部署与发布

从框架仓库根目录运行命令，或使用绝对路径。解释器名为 `python3` 的系统使用该命令。

### 1. 设置签名密钥

签名机需要 Python 3.11 或更高版本、OpenSSH 和 OpenSSL 3。生成 Ed25519 归档签名密钥，私钥保留在签名机。将命令输出的 64 个小写十六进制字符的公钥写入各节点配置。SSH 主机密钥独立管理。

~~~sh
openssl genpkey -algorithm ED25519 -out build.pem
python ModRuntime/Packaging/Service.py public-key build.pem
~~~

### 2. 准备全部工作节点

使用已校验的 SDK Bundle 和匹配游戏源码，初始副本中不要预装生成的宿主 SDK。在 `node.json` 中使用绝对路径。下例准备 `windows-linux` 发行的 Windows 部分。在合适的其他节点上配置两个匹配的 Linux 目标键和工具链。

~~~json
{
  "project": "D:/Game/MyGame.uproject",
  "editorTarget": "MyGameEditor",
  "gameTarget": "MyGame",
  "engine": "D:/UE/Engine",
  "mbt": "D:/UMF/ModBuildTool.exe",
  "mdt": "D:/UMF/ModSDKTool.exe",
  "bundle": "D:/SDK/MyGameSDK",
  "configuration": "Shipping",
  "backend": "Pak",
  "release": "1.0",
  "buildPublicKey": "<64 lowercase hexadecimal characters>",
  "targets": ["Win64-x64", "Win64-arm64"]
}
~~~

~~~text
python ModRuntime/Packaging/Worker.py prepare node.json D:/Releases/1.0
~~~

节点安装宿主 SDK、构建游戏、Cook 并暂存基础发行，自动运行游戏端 Cook 检查器并验证发行关联。分发准备好的 Stage，保留供后续 Mod 构建使用的匹配发行数据。随游戏保留 Stage 的 `ModRuntimeRelease.json`。其中记录发行身份及公钥。

### 3. 绑定 SSH 端点

使用公钥认证的专用账号，在 OpenSSH `ForceCommand` 中固定解释器及脚本绝对路径。各工作节点仅接受签名机连接。工作节点账号和面向作者的签名服务账号分别绑定下面第一行和第二行，并替换为实际目录。

~~~text
/usr/bin/python3 /srv/umf/ModRuntime/Packaging/Worker.py serve /srv/releases/1.0
/usr/bin/python3 /srv/umf/ModRuntime/Packaging/Service.py serve /srv/services/1.0
~~~

关闭交互式终端、端口转发、agent 转发及用户环境变量。标准输出留给协议，诊断使用标准错误。固定各端点的 Ed25519 SSH 主机公钥。编译器和 Cook 工具会处理提交的材料。使用无私钥和敏感数据的独立低权限工作节点，限制网络、存储、并发及进程寿命。处理不受信输入后还原或替换工作环境。工作节点不得访问签名凭据或签名服务的可写安装目录。

### 4. 发布服务并交付作者套件

在 `service.json` 设置以下字段。

| 字段 | 值 |
| --- | --- |
| `bundle`、`mdt`、`key` | 签名机上已校验 SDK Bundle、MDT、Ed25519 签名私钥的绝对路径。 |
| `endpoint` | 面向作者的服务连接记录。 |
| `nodes` | 将包类型的每个目标键映射到对应工作节点连接的对象。同一工作节点负责多个目标时可复用连接记录。 |
| `packageKind` | 默认 `all`，也可选择 `windows-linux` 或 `macos` 对应目标集合。 |

每条连接记录在 `hostKey` 中填写端点的 Ed25519 SSH 主机公钥。

~~~json
{
  "host": "build.example.com",
  "port": 22,
  "user": "modbuild",
  "hostKey": "ssh-ed25519 <base64>"
}
~~~

若原生 Mac 游戏要求相同 Team ID 的库验证，在对应节点设置 `macTeamId`。在 Mac 上运行签名服务并配置 `mbt` 和 `macSigning`，后者包含 `team`、40 位十六进制签名证书指纹 `identity` 及 `approvals` JSON 的绝对路径。在批准文件中，将源码快照 SHA-256 映射到各目标名和批准的 ad hoc 镜像 SHA-256。按游戏发行流程签名和公证暂存应用。 [Apple 库验证](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.security.cs.disable-library-validation)

发布到新服务目录。发布过程核对全部所需节点的游戏发行版本、SDK 和签名身份。

~~~text
python ModRuntime/Packaging/Service.py publish service.json <service-release-directory>
~~~

仅分发 `Author/`，其中包含两个 Editor 插件、原生头文件和服务绑定。服务清单、节点数据和签名密钥留在发行方。轮换签名密钥时准备并发布匹配的游戏及服务发行版本。

## 安装与准入 Mod 包

已发布的 `.mod` 是 Ed25519 签名的单文件 UMFMOD v5 归档。逻辑清单记录 Mod 身份、版本、包命名空间、生命周期及扩展声明。受签名保护的索引将各目标的 Cooked 载荷、注册表数据、Shader 产物及可选原生库绑定到游戏发行身份与完整性摘要。扩展声明版本独立于归档版本。

加载器校验签名和载荷完整性，并要求精确匹配宿主平台和架构。宿主须匹配游戏发行、UE 构建、SDK 契约、基础注册表和 Cook Profile。旧格式归档和缺少正确宿主载荷时不兼容。未加密的 Cooked 内容须位于各自独立包根。包根或路径冲突会导致准入失败。

| 宿主 | `ModRuntimeRelease.json` 的位置 | 顶层 `.mod` 文件目录 |
| --- | --- | --- |
| Windows 和 Linux | 实际游戏可执行文件旁 | 该可执行文件旁的 `Mods/` |
| macOS | 签名应用内的 `Contents/Resources` | `~/Library/Application Support/Epic/<工程名>/Mods/` |
| Windows PIE | `<工程>/Binaries/Win64/` | `<工程>/Binaries/Win64/Mods/` |

Windows PIE 须启用 **Allow Cooked Content in the Editor**。IoStore Editor 使用 `-UsePaks -UseIoStore` 启动。若需加载无版本 Cooked 资产，在 `Config/DefaultEngine.ini` 的 `[ConsoleVariables]` 节加入 `s.AllowUnversionedContentInEditor=1`。

在 `Config/DefaultGame.ini` 的 `[ModLoader]` 节设置策略。

| 目的 | 设置 |
| --- | --- |
| 关闭启动发现或目录监听 | `bLoadAtStartup=False` 或 `bWatchForChanges=False`。 |
| 选择一个集合并指定必需 Mod | `+EnabledMods=<ModId>` 和 `+RequiredMods=<ModId>`。用 `bEnableAllMods=False` 并保持启用列表为空来选择空集合。 |
| 固定精确归档 | `+PinnedArchives=<ModId>=<归档 SHA-256>`。 |
| 启用归档许可名单 | 使用打包结果中的 `sha256`，为每个批准包添加 `+TrustedPackageSha256=<digest>`。名单有内容时默认启用。`bEnforcePackageAllowlist=True` 即使名单为空也强制匹配。`False` 关闭检查。 |
| 授予玩法能力 | `+ExtensionGrants=<ModId>=<权限 ID>`。 |
| 在匹配的 Pak 发行中允许获准的原生代码 | `bAllowNativeExtensions=True`。分别审批源码、归档及玩法授权。原生库具有游戏进程权限。构建服务使用 SDK C ABI，并检查目标镜像及批准的系统导入。 |
| 准入注册表不同的兼容目标或获准的等价归档 | 各兼容目标的 `NetworkBaseCompatibilitySha256` 均设置为获准的共同摘要。对于获准的等价 Mod 发行，使用 `+GameplayReleases=<归档 SHA-256>=<ReleaseId>=<兼容性 SHA-256>`。 |

游戏代码可在开放玩法前于 Game Thread 调用 `IModLoaderModule::LoadPackage` 或 `LoadDirectory`，并处理完成结果。监听目录可发现新包。验证替换版本时启动新进程。

## 验证完整发行

1. 用匹配的 Editor 打开干净的制作工程，安装并启用 `Author/Plugins/` 下的两个插件。配置发行方批准的 SSH 身份及系统 OpenSSH。制作编辑器使用 UE 自带的 Python 3.11。创建并保存独立包根下的纯内容工程插件，以及其中的测试资产或地图。
2. 若验证 Event，在内容插件中创建继承 **Mod Instance** 的具体蓝图类。在 **On Mod Register** 中用 **Register Mod Extension** 注册游戏 SDK 的 ID 和匹配的观察回调。创建版本 2 扩展清单 `{"schemaVersion":2,"contracts":[{"id":"<published-event-id>"}]}` 并填入实际 ID。SDK 会补齐签名。在游戏中授予能力，并观察测试是否收到 Event。
3. 选择 **Mod → 打包 Mod…**，选择内容插件，输入三段版本号（例如 `1.0.0`），按需选择清单后开始打包。套件的全部目标必须通过。完整包默认位于 `Saved/PackagedMods/<名称>-<版本>.mod`。出错时查看 `Saved/ModPackaging/<任务>/Editor.log` 和 `Result.json`。服务需要网络，当前未提供公开注册或任务调度。客户端取消时，节点可能短暂继续工作。
4. 将完整包安装到匹配的暂存游戏。检查准入、资产发现和加载、材质、World 行为、一个未授权或不兼容的场景，以及关闭行为。使用原生回调、多人或存档时分别验收。按实际引擎、架构、配置、内容后端及渲染环境记录已验证的发行组合。链接、Cook 和归档检查分别覆盖各自阶段。

作者套件随附独立指南，供编写完整扩展清单及使用原生回调。 [Mod 作者指南](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)
