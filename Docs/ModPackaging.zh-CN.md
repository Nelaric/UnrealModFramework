<!-- Copyright (c) 2026 Nelaric Contributors -->

# Mod 的发行、打包与加载

作者使用[发行 SDK 的制作插件](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)。本指南面向游戏发行方和框架维护者。游戏版本、引擎构建及 SDK 公共契约共同决定一批可用的发行目标。默认包覆盖六个目标。独立 macOS 包覆盖 Mac x64 和 Mac arm64。Windows/Linux 包覆盖 Win64 x64、Win64 arm64、Linux x64 和 LinuxArm64 arm64。发行服务发布前必须准备其包类型要求的全部目标。

## 作者工作流

安装游戏方提供的两个 Editor 插件，在独立 UE 工程中保存内容插件或工程资产。独立原生扩展使用与 Content 平级的 Native 目录。选择 **Mod → 打包 Mod…**，填写版本、选择扩展清单，提交一次即可。任务从发行 SDK 读取服务地址、包类型和契约。它会将资产、源码和逻辑声明上传到该游戏的构建服务。客户端接收、核对并原子发布 `<名称>-<版本>.mod`。在包支持的宿主上，将文件安装到对应游戏版本的 Mods 目录。取消或失败时，残留的任务文件不能被 Runtime 加载。

作者环境需要游戏方匹配的 UE Editor、随 UE 提供的 Python 3.11 和系统 OpenSSH 客户端。发行方在接入开发者时准备好服务访问身份，例如工作站上的系统 SSH agent。打包过程不交互，不读取用户 SSH 配置，不转发 agent，也不接受自定义构建命令。普通开发 SDK 可以用来编辑，正式发行套件才带有服务绑定。开发者无需安装平台 SDK、编译器或运行发布命令。

## 构建环境与许可

发行方管理一套可信的签名服务和多个独立构建节点。一个节点可承担多个目标。框架使用 UBT、AutomationTool、Turnkey、预配置的编译器和系统签名工具。节点环境可由游戏方制作成固定版本的机器镜像。镜像中预装匹配游戏的 UE、相应平台的引擎模块、shader 工具、编译器、系统库和 SDK。先按[仓库的开发流程](DevelopmentWorkflow.zh-CN.md)在各宿主上构建原生框架工具。单独的 Launcher 安装不保证带有全部 Game 架构的预编译库。需要时发行方从有权使用的源码构建引擎和第三方依赖，并预编译目标所需模块。

| UBT 平台 | CPU | UE Cook 平台 | 游戏方节点上使用的工具 |
| --- | --- | --- | --- |
| Win64 | x64 | Windows | Windows x64，MSVC x64，Windows SDK |
| Win64 | arm64 | Windows | Windows x64，MSVC x64_arm64，ARM64 系统与引擎库 |
| Linux | x64 | Linux | UE Linux SDK 的 x86_64-unknown-linux-gnu |
| LinuxArm64 | arm64 | LinuxArm64 | UE Linux SDK 的 aarch64-unknown-linux-gnueabi |
| Mac | x64 | Mac | Apple Mac，Xcode、Metal、macOS SDK，x86_64 |
| Mac | arm64 | Mac | Apple Mac，同一组工具，arm64 |

每次 Game 构建和 DLC Cook 都显式指定平台和架构。共享 Cook 平台名的目标也有独立的工作目录和发行数据。Windows ARM64EC 不在集合内。Mac 分别生成两个薄 Mach-O。Linux 读取引擎指定的 SDK 版本和目标 sysroot，支持 Windows 交叉编译或具备相应多架构工具链的 Linux x64 节点。UE 5.6 使用 v25。选用带有目标库的发行镜像。若项目的跨平台导出配置不一致，MBT 会拒绝复用 Editor 元数据，应使用匹配该系列目标的原生节点。

节点准备运行 Turnkey 的 VerifySdk 与 UpdateIfNeeded，并实际构建游戏。Turnkey 只可使用部署方已获授权并配置的安装源。Windows 通过 vswhere 和 vcvarsall 选择工具，可在节点镜像中固定 UMF_MSVC_VERSION、UMF_WINDOWS_SDK_VERSION。节点向 UBT 传入选中的完整版本。Linux 读取 LINUX_MULTIARCH_ROOT 或 UE 内置 SDK 目录。Mac 使用 xcrun 选择 Xcode 的 clang++、Metal 与系统 SDK。vtool 从已链接的 Game 读取最低部署版本，扩展使用相同版本。节点运行时复核编译器、Editor、UAT、项目模板、原生头文件和基础发行文件的指纹。引擎安装与依赖库仍需由部署方设为只读、版本固定。

- [Epic 的 Linux 要求和工具链](https://dev.epicgames.com/documentation/unreal-engine/linux-development-requirements-for-unreal-engine)说明了官方交叉编译支持范围。是否具备 ARM64 能力以目标 Game 链接和 Cook 结果为准。
- [Microsoft 的命令行工具说明](https://learn.microsoft.com/en-us/cpp/build/building-on-the-command-line)列出了主机与目标工具组合。
- [Epic 的 macOS 要求](https://dev.epicgames.com/documentation/unreal-engine/macos-development-requirements-for-unreal-engine)和 [Apple 开发者协议](https://developer.apple.com/support/terms/apple-developer-program-license-agreement/)决定了 Apple SDK 的部署条件。使用有许可的苹果硬件。
- 引擎和平台 SDK 留在获授权的构建机器上。发行方应按[Unreal Engine EULA](https://www.unrealengine.com/eula/unreal)确认 Engine Tools 的发行渠道、接收者权限和第三方材料的分发范围。不要把私有节点目录公开给作者。

## 部署顺序

以下命令从插件根目录执行。配置中的路径一律使用节点上的绝对路径。推荐短工作路径，避免 Windows 和 UAT 命令行路径长度限制。准备一个未安装生成版 SDK 的游戏源码副本，以及其通过 MDT 校验的 SDK Bundle。每台机器使用同一批游戏源码和公共 SDK，包括 `Host/Plugins` 和 `Native`。作者套件中的两个插件需匹配作者 Editor 的平台和 BuildId。

### 1. 设置发布身份

签名主机安装 Python 3.11+、OpenSSH 和 OpenSSL 3。生成独立的 Ed25519 发布密钥并保护其读权限。节点与客户端都不需要这把私钥。

```sh
openssl genpkey -algorithm ED25519 -out build.pem
python3 Packaging/Service.py public-key build.pem
```

只把输出的 64 位十六进制公钥写到节点配置。SSH 的服务器主机密钥用于验证传输端点，和归档签名密钥分开管理。

### 2. 准备各构建节点

下面是一台 Windows 节点的配置示例。其他节点使用相应的宿主工具和目标分工。分工只影响调度，最终发布始终要求完整集合。

```json
{
  "project": "D:/Source/Game/Game.uproject",
  "editorTarget": "GameEditor",
  "gameTarget": "Game",
  "engine": "D:/UE/Engine",
  "mbt": "D:/UMF/ModBuildTool.exe",
  "mdt": "D:/UMF/ModSDKTool.exe",
  "bundle": "D:/SDK/GameModSDK",
  "configuration": "Shipping",
  "backend": "Pak",
  "release": "1.0",
  "buildPublicKey": "<发布公钥>",
  "targets": ["Win64-x64", "Win64-arm64"]
}
```

```text
python Packaging/Worker.py prepare node.json D:/R/1.0
```

每个目标单独复制游戏、安装宿主版 SDK、编译本机 Development Editor 与指定的 Game，运行基础发行 Cook 和 Stage。MDT 校验链接回执、实际暂存镜像、SDK 的 contractHash、projectionHash 和 nativeABIHash、容器及与 Cook 输出相同的 AssetRegistry.bin。节点在临时目录完成所有分配目标的准备和校验后，再发布 Stage、发行数据和 Cook 模板。修正准备失败的工具链或构建输入后，可以向同一发行目录重试。

随游戏发布 Stage 中的 `ModRuntimeRelease.json`，Windows 和 Linux 上保持它与实际游戏可执行文件同级。Mac 应用会将它放入 Contents/Resources，随后再完成应用的最终签名和公证。Mac 的可写 Mods 和 ModCache 位于 UE 的用户设置目录下，默认是 `~/Library/Application Support/Epic/<游戏工程名>/`，安装 Mod 不修改已签名的 .app。PIE 在项目 `Binaries/Win64` 读取匹配的发行文件。手动加载也必须匹配该文件。宿主应保护该信任根，禁止 Mod 修改它。

### 3. 开通受限服务

用 OpenSSH 的 ForceCommand 为节点绑定固定程序和目录。只允许签名主机访问工作节点。下例是 Linux 节点的固定命令，Windows 使用对应的 Python 绝对路径。

```text
/usr/bin/python3 -E -s -B /srv/umf/Packaging/Worker.py serve /srv/releases/1.0
```

将签名服务的专用账号绑定到下列命令，并禁止交互式终端、端口转发、agent 转发和用户自定义环境。两级账号均只接受公钥认证。在受信任的渠道核对各端点的 Ed25519 SSH 主机公钥。协议使用标准输入和输出，请将登录提示和诊断送到标准错误。

```text
/usr/bin/python3 -E -s -B /srv/umf/Packaging/Service.py serve /srv/service/1.0
```

每个连接独立运行一个有界任务。**编译器和 UE Cooker 会处理用户输入。临时目录、源文件白名单、签名及 SSH 都不能提供执行隔离。** 部署方须使用独立低权限、无密钥、无敏感私有数据的工作环境，并限制网络、磁盘、并发和进程寿命。接收不受信任的作者输入时，使用每次任务后销毁或还原的隔离机器。签名服务不能与该环境共享凭据或可写安装目录。当前程序不提供公网身份注册、虚拟机管理或配额调度。

### 4. 发布制作套件

服务配置含 `bundle`、`mdt`、`key` 三个绝对路径、作者使用的 `endpoint` 和节点映射 `nodes`。每个连接记录采用同样的格式。

```json
{
  "host": "build.example.org",
  "port": 22,
  "user": "modbuild",
  "hostKey": "ssh-ed25519 <主机公钥的 Base64 内容>"
}
```

`nodes` 是对象，值为各目标对应的连接记录。默认 `packageKind` 为 `all`，要求 Win64-x64、Win64-arm64、Linux-x64、LinuxArm64-arm64、Mac-x64 和 Mac-arm64。发行方可设置 `"packageKind": "macos"` 为独立 macOS 发行套件，此时 `nodes` 必须恰好包含 Mac-x64 和 Mac-arm64。设置 `"packageKind": "windows-linux"` 时，`nodes` 必须恰好包含 Win64-x64、Win64-arm64、Linux-x64 和 LinuxArm64-arm64。一个账号可以负责多个目标。发布命令主动联系节点，核对该包类型的全部发行记录、公共契约、UE 版本、SDK 和发布公钥，再冻结配置。

```sh
python3 Packaging/Service.py publish service.json /srv/service/1.0
```

仅分发 Author 子目录。它含两个插件、头文件、契约及绑定到该发布目录的服务地址。Catalog.json、节点和签名密钥留在发行方。任一目标无法提供匹配的材料时，作者套件不会发布。

### 5. 原生代码与 macOS 库验证

独立原生代码使用现有 C ABI，需要所有目标采用 Pak，宿主启用 bAllowNativeExtensions，扩展声明采用 schema 2。服务编译所有 C/C++ 翻译单元，并强制包含注册函数声明。MBT 检查镜像格式、CPU 和导出入口。节点验证动态库的导入项，Windows 上的 Linux 交叉编译复用 Linux 宿主的 ELF64 导入检查。宿主在加载前再核对摘要与系统库导入，World 注册仍需通过签名、授权和生命周期校验。不要向普通用户开放任意原生代码执行。

macOS 节点生成并验证 ad hoc 签名。若游戏要求同 Team ID 库验证，节点准备配置必须包含 `macTeamId`。此时签名服务须运行在 Mac 上，配置 `mbt` 路径与 `macSigning` 对象。该对象包含 `team`、`identity`（签名证书的 40 位指纹）及 `approvals`（发行方控制的 JSON 文件路径）。批准表按源快照摘要与目标名映射到审核通过的 ad hoc 镜像 SHA-256。未批准时任务会报告这些标识并拒绝签名。签名主机只为批准的精确镜像调用 codesign，重新检查 Team ID、导出、大小和摘要。应用公证、密钥保管和权限审核属于游戏方的发行责任。参见 [Apple 库验证规则](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.security.cs.disable-library-validation)。

## 单次任务的职责边界

| 位置 | 职责 |
| --- | --- |
| DevelopmentEditor | 保存源选择、迁移工程资产、收集生命周期及声明、提交任务、展示结果 |
| Packaging/Submit.py | 固定地址传输、不可变源码快照、完整下载后原子提交 |
| Packaging/Worker.py 与 Toolchain.py | 发行准备、独立工作目录、DLC Cook、编译及调用检查器 |
| Packaging/Service.py | 发行集合核对、调度、同一声明与快照绑定、服务端回读验证、归档与签名 |
| ModSDKTool 与 ModBuildTool | 各自维护 SDK 和单个真实目标的构建证明，均不提供 Mod 目标选择参数 |
| ModHeaderTool | 在正式链接校验单元中按启用绑定时的值校验 MOD_API_BOOTSTRAP，不参与平台调度 |
| ModRuntimeEditor 的 ModInspectCook | 调用 ModLoader 的只读检查入口，不安装、不注册、不挂载中间产物 |
| ModLoader 私有归档、容器和库实现 | 验证完整包、选择宿主、准备内容、检查和挂载容器、获取和释放原生代码 |
| ModAPI、生命周期和会话 | 使用同一逻辑 Mod 的依赖、权限、Hook、Event、Service 与 World 扩展 |

矩阵唯一来源为 [ModPackageTargets.inl](../ModRuntime/Source/Runtime/ModLoader/Private/ModPackageTargets.inl)。未来可替换服务的物理构建、签名归档和 ModLoader 的准备/加载实现。上层提交请求、SDK 公共符号、逻辑清单、会话与扩展回调无需枚举目标，也无需知道缓存或挂载方式。

## 当前物理格式

UMFMOD v5 使用 64 字节小端头。头依次包含 8 字节魔数、16 位主版本和次版本、32 位头长度以及 6 个 64 位整数。整数依次记录清单偏移和长度、索引偏移和长度、文件总长度及包类型。类型 0 覆盖六个目标，类型 1 为独立 macOS 包，类型 2 为四目标 Windows/Linux 包。头之后是 UTF-8 逻辑清单、连续载荷、UTF-8 索引和 64 字节 Ed25519 签名。签名消息是 ASCII 的 `UMFMOD5:` 加上头、清单和索引顺序拼接的 SHA-256 小写十六进制文本。

清单只出现一次。该包类型所需的数据组按私有矩阵顺序排列，每组绑定清单摘要与实际 Game 发行文件。cookProfileId 是 profile 原始 UTF-8 文本摘要。条目按路径排序，记录大小和 SHA-256，偏移由长度累加。全包上限 64 GiB、清单 1 MiB、索引 64 MiB，共 65,536 个条目。每目标最多 128 个容器，一份原生库最多 64 MiB。

Runtime 先用宿主公钥验证元数据，按当前宿主的平台与架构精确选择目标。目标索引可包含受支持目标的子集，缺少当前宿主目标时返回不兼容。Runtime 校验已提供目标的唯一性和索引顺序，核对当前发行数据，在一次流式遍历中计算已提供载荷的摘要和整包摘要，并核对原生镜像的处理器与格式。它只展开所选目标，缓存按整包摘要、架构、Cook 平台隔离。复用前重新核对目录与全部文件。挂载期间检查包根、包身份、宿主冲突、注册表及 shader 资源。公钥签名证明构建来源，无法代替整包许可名单、原生代码授权、实际 SDK 绑定和玩法权限。

## 本次验证范围

验证采用 UE 5.6.1、MSVC 14.44 和本机临时游戏 Harbor。宿主导出一个 Hook，使用生成的 SDK 重新链接 Editor 和 Game。节点实际执行基础版本 Cook、发行暂存和 MDT 校验。下面的三组是构建节点的中间产物。

| Win64/x64 配置 | 实际生成并检查的文件 |
| --- | --- |
| Development、Pak | DLC Pak 和独立 Hook DLL，还通过工作节点的二进制协议传回并复核摘要 |
| Development、IoStore | DLC Pak、UTOC 和 UCAS |
| Shipping、Pak | DLC Pak 和独立 Hook DLL |

最终的 UE 检查器在三组产物上均返回 0 个错误和 8 个警告。警告来自临时工程未安装 ACLPlugin 压缩配置资产。已暂存的 Development 游戏拒绝了签名错误、签名有效但目标集为空、文件头版本为 4 的三类输入。服务拒绝缺少目标的发行配置。MBT 拒绝将真实 x64 DLL 作为 ARM64 镜像。

当前机器缺少 Win64 ARM64 编译组件和 UE Linux v25 多架构工具链，也没有接入有授权的 Apple 节点。其余五个目标、跨主机 SSH 调度、Mac 应用与库签名、完整包的签名发布，以及各宿主的挂载、原生回调和卸载均待实机验收。本次没有生成正式 .mod。节点检查不执行作者的原生代码，不能代替游戏内验证。

## 限制与后续验证

首版需要网络，保留六组真实载荷的冗余。发行方需部署构建机器、签名和受控访问环境。服务顺序调度，尚无队列、断点续传或远端取消协议。签名轮换需要发布匹配的游戏与服务。支持的内容需有资产或地图，原生扩展不支持自定义构建脚本、UE 动态模块和第三方动态依赖。基础发布目前使用单体 Game。签名、哈希、容器检查和链接不能证明所有资产在 Shipping 中正确运行。

旧单目标包、旧打包请求、隐式 x64 回退和 UE 模块包入口均已移除。基础发布、注册表与容器类型只从宿主发行文件读取。手动加载的 FLoadPolicy 不再包含这些字段。FMountedPackage 用不可解析的原生内容句柄取代公开的文件路径和摘要，网络握手使用 ReadGameplayRelease 返回的逻辑身份。扩展声明的版本独立于物理包版本。TestSuite 的 PackagedExtensionTests.cpp 和 Fixtures/Packages.h 引用了已删除的加载接口或字段，需改为默认 FLoadPolicy 与 HasNativeExtension()。旧单目标样本、PackageCases.py 的索引变异和旧请求也需要在独立变更中适配。应使用同一份真实六目标包覆盖各目标，分别验证 Pak、IoStore、原生导入与注册、材质、蓝图生命周期、缺失/重复目标、非宿主载荷损坏、错误签名、发行不匹配、缓存复用和卸载。需要构造已签名异常包时，只能使用隔离的测试签名身份。
