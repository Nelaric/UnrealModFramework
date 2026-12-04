<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](ModPackaging.md) | 简体中文

# Mod 打包与发行

每个游戏发行版本交付匹配的暂存游戏和作者套件。发行方运营构建服务、选择包类型并签名。作者通过[制作编辑器](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)提交一次内容和声明。

## 发行目标与构建环境

| UBT 平台 | 架构 | UE Cook 平台 |
| --- | --- | --- |
| Win64 | x64、arm64 | Windows |
| Linux | x64 | Linux |
| LinuxArm64 | arm64 | LinuxArm64 |
| Mac | x64、arm64 | Mac |

默认包类型 `all` 要求全部六个目标。`windows-linux` 要求前四个目标，`macos` 要求两个 Mac 目标。节点键采用 `<UBT 平台>-<架构>`。服务必须为所选包类型准备全部目标。矩阵不含 ARM64EC 和 Mac 通用镜像。两个 Mac 架构各用一份薄镜像。 [目标定义](../ModRuntime/Source/Runtime/ModLoader/Private/ModPackageTargets.inl)

使用完整且匹配的 UE 构建，包括目标引擎库、UBT、AutomationTool、Turnkey、编译器、系统 SDK 和 Shader 工具。Win64 使用 MSVC 及配套的 Windows SDK 和引擎库。Linux 和 LinuxArm64 使用由 UE 选定的工具链和 sysroot。Mac 使用获授权并安装 Xcode、Metal 和 macOS SDK 的 Mac。准备节点前配置全部目标库。仅安装 Editor 可能缺少 Game 架构或工具。引擎和平台 SDK 应留在获授权的构建机器上，并遵守适用的发行条款。 [Unreal Engine EULA](https://www.unrealengine.com/eula/unreal) · [Linux 工具链要求](https://dev.epicgames.com/documentation/unreal-engine/linux-development-requirements-for-unreal-engine) · [macOS 要求](https://dev.epicgames.com/documentation/unreal-engine/macos-development-requirements-for-unreal-engine)

工作节点使用 `Pak` 或 `IoStore` 准备 `Development` 或 `Shipping` 发行。原生回调要求所选目标全部使用 Pak。目标矩阵说明工具接受的输入。发布支持声明前，在真实游戏中验证确切的发行构建和后端。 [发行验收](Architecture.zh-CN.md#未来设计与发行验收)

## 部署构建服务

使用已通过校验的[游戏 SDK Bundle](GameIntegration.zh-CN.md#生成游戏-sdk)及其匹配的游戏源码，初始副本中不要预装生成的宿主 SDK。在节点和服务配置中使用绝对路径。下列命令从仓库根目录执行，按环境使用 `python3`。

1. **设置签名身份。** 签名机需要 Python 3.11+、OpenSSH 和 OpenSSL 3。生成 Ed25519 归档签名密钥，私钥保留在签名机。将输出的十六进制公钥复制到各节点配置。SSH 主机密钥独立管理。

   ~~~sh
   openssl genpkey -algorithm ED25519 -out build.pem
   python ModRuntime/Packaging/Service.py public-key build.pem
   ~~~

2. **准备各构建节点。** 安装 Python 3.11+、OpenSSH、所分配目标的构建工具以及匹配的框架工具。工作节点使用 Turnkey 和本机获授权的安装源。下例准备两个 Windows 目标，`engine` 指向 UE 的 `Engine` 目录。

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

   节点安装宿主 SDK、构建目标游戏，并 Cook 和暂存基础发行。校验后发布 Stage 及后续 Mod 构建需要的配套数据。发行游戏时使用准备好的 Stage。

3. **绑定 SSH 端点。** 使用仅接受公钥认证的专用账号，设置 OpenSSH `ForceCommand`。工作节点只接受签名机访问。将各工作节点账号绑定到 `Worker.py serve <准备好的节点目录>`，作者访问账号绑定到 `Service.py serve <服务发行目录>`，均使用绝对路径和固定的 Python 解释器。关闭交互式终端、端口转发、agent 转发及用户环境变量。保留标准输出供协议使用，诊断送到标准错误。固定各端点专用的 Ed25519 SSH 主机公钥。

   编译器和 UE Cooker 会处理提交的材料。在无私钥、无敏感数据的独立低权限环境中运行任务，限制网络、磁盘、并发和进程寿命。接收不受信任的输入时，每次任务后还原或替换运行环境。工作节点不得访问签名凭据或签名服务的可写安装目录。

4. **发布发行版本与作者套件。** 创建 `service.json`，提供 `bundle`、`mdt`、`key` 的绝对路径，作者端点 `endpoint`，以及将每个目标键映射至工作节点连接的 `nodes`。连接对象包含 `host`、`port`、`user` 及格式为 `ssh-ed25519 <base64>` 的 `hostKey`。发布目标子集时设置 `packageKind`。发布到新的服务目录。

   ~~~text
   python ModRuntime/Packaging/Service.py publish service.json <service-release-directory>
   ~~~

   发布过程核对全部所需节点的发行版本、SDK 和签名身份。仅分发服务输出中的 `Author/`，其中包含两个 Editor 插件、原生头文件和服务绑定。按作者使用的 Editor 平台和 BuildId 构建作者套件。服务目录清单、节点数据和签名密钥留在发行方。轮换签名密钥时，重新准备并发布匹配的游戏和制作服务。

发行原生包时，审批源码并在游戏中启用原生执行。服务按 SDK 的 C ABI 构建目标库，并检查目标镜像与允许的系统导入。如果 Mac 游戏要求相同 Team ID 的库验证，在节点指定 `macTeamId`。在 Mac 上运行签名服务，设置 `mbt`，并配置 `macSigning` 中的 `team`、签名证书指纹 `identity` 和 `approvals` JSON 路径。批准文件按源码快照摘要记录各目标获准的 ad hoc 镜像 SHA-256。按发行方流程为暂存游戏签名和公证。 [Apple 库验证](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.security.cs.disable-library-validation)

## 包格式与兼容性

`.mod` 是采用 Ed25519 签名的单文件 UMFMOD v5 归档。包内一份逻辑清单记录 Mod 身份、版本、包命名空间、生命周期和扩展声明。受签名保护的索引绑定游戏发行版本及各目标的 Cooked 内容、注册表信息、Shader 产物和可选原生库的摘要。各目标共享同一 Mod ID 和声明。扩展清单版本独立于归档版本。

加载器校验签名和载荷完整性，并要求声明包类型中存在准确的平台和架构。宿主须匹配游戏发行、引擎、SDK 契约、基础注册表和 Cook Profile。旧格式归档及不兼容目标会被拒绝。发行服务输出包含全部必需载荷。缺少当前宿主的确切载荷时视为不兼容。未加密的 Cooked 内容须位于 Mod 独立包根中。包根和包路径冲突会导致准入失败。

## 安装与加载

保留 Stage 中的 `ModRuntimeRelease.json`，它记录游戏发行身份和签名公钥。在 Windows、Linux 上放在实际游戏可执行文件旁，在 Mac 上保留在签名应用的 `Contents/Resources` 中。顶层 `.mod` 文件的默认安装位置如下。

| 宿主 | Mods 目录 |
| --- | --- |
| Windows 和 Linux | 实际游戏可执行文件旁的 `Mods/` |
| macOS | 签名应用外的 `~/Library/Application Support/Epic/<工程名>/Mods/` |
| Windows PIE | `<工程>/Binaries/Win64/Mods/`，匹配的发行文件放在 `Binaries/Win64/` |

Windows PIE 须启用 **Allow Cooked Content in the Editor**。IoStore Editor 运行需要 `-UsePaks -UseIoStore`。读取无版本 Cooked 资产时，在 `Config/DefaultEngine.ini` 的 `[ConsoleVariables]` 节加入 `s.AllowUnversionedContentInEditor=1`。

在 `Config/DefaultGame.ini` 的 `[ModLoader]` 节设置启动策略。`bLoadAtStartup=False` 关闭启动加载，`bWatchForChanges=False` 关闭目录监听。监听可发现新包。验证替换版本时启动新进程。宿主代码可在开放玩法前手动加载文件或目录，并获取 Game Thread 上的完成结果。 [加载器 API](../ModRuntime/Source/Runtime/ModLoader/Public/ModLoader.h)

- 使用 `+EnabledMods=<ModId>` 和 `+RequiredMods=<ModId>` 指定集合。设置 `bEnableAllMods=False` 并保持启用列表为空可选定空集合。使用 `+PinnedArchives=<ModId>=<归档 SHA-256>` 固定精确版本。
- 配置 `+TrustedPackageSha256=<digest>` 后，默认启用归档许可名单。使用 `bEnforcePackageAllowlist=True` 可强制匹配，即使名单为空。`False` 关闭此项检查。使用打包结果中的 `sha256`。
- 使用 `+ExtensionGrants=<ModId>=<权限 ID>` 授予所需玩法能力。`bAllowNativeExtensions=True` 在兼容的 Pak 发行中单独启用原生执行。ABI 和玩法权限仍需校验。 [信任契约](Contracts.zh-CN.md#信任与原生-abi)
- 兼容端之间的注册表不同时，将 `NetworkBaseCompatibilitySha256` 设置为相同的批准值。必要时用 `+GameplayReleases=<归档 SHA-256>=<ReleaseId>=<兼容性 SHA-256>` 绑定获准的等价 Mod 版本。 [多人契约](Contracts.zh-CN.md#多人游戏与存档)

成功打包确认构建与归档校验完成。发行前验证实际加载、扩展行为及关闭流程。失败或中断的任务不产生可安装结果。服务需要网络，当前没有公开注册或任务调度服务。客户端取消后，工作节点可能继续运行一段时间。
