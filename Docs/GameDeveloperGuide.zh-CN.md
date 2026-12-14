<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](GameDeveloperGuide.md) | 简体中文

# 游戏开发者指南

启用 ModFramework、开放玩法能力、生成游戏 SDK，并发布版本匹配的游戏和 Mod 作者 SDK。UnrealModFramework 面向 UE 5.6.1 及更高版本。使用游戏构建所需的 UE 安装、平台 SDK 和工具链。按作者采用的 Editor 平台、架构和 BuildId 构建作者 SDK。

## 安装 ModFramework

获取与构建机器操作系统和架构匹配的发行物。从框架仓库导出时，在仓库根目录运行以下命令。

| 构建平台 | C++20 工具链 | 构建 ModTool | 导出发行物 |
| --- | --- | --- | --- |
| Windows x64 | MSVC 和 Windows SDK | `.\UnrealPlugins\ModFramework\Tools\Build.bat` | `.\Scripts\GetDevelopmentPlugin.bat` |
| Linux x64 | GNU C++ | `sh UnrealPlugins/ModFramework/Tools/Build.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |
| macOS x64 / ARM64 | Xcode 或命令行工具中的 AppleClang | `sh UnrealPlugins/ModFramework/Tools/Build.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |

构建脚本使用仓库内的 CMake 4.4.5 命令行程序和宿主机的 C++20 工具链，将 ModTool 构建到 `UnrealPlugins/ModFramework/Tools/build/ModTool/`。UHT 直接使用 `UnrealPlugins/ModFramework/Tools/ThirdParty/libclang/` 下的 libclang 21.1.8 和共用资源头。两项依赖均可离线使用。导出命令将插件写入 `UnrealPlugins/ModFramework/Intermediate/Dist/ModFramework/`，仅携带当前宿主所需的 CMake 和 libclang。游戏目标平台可以与构建宿主不同。

将发行物复制到 `<游戏>/Plugins/ModFramework/`，在 UE C++ 工程的插件设置或 `.uproject` 中启用 `ModFramework`。打开 Editor 前按[宿主构建流程](#构建宿主)编译。安装后的原生工具位于插件的 `Tools/build/<tool>/`。

插件已包含 [Wasmtime 48.0.11 头文件和静态库](../UnrealPlugins/ModFramework/ThirdParty/Wasmtime/README.md)，支持 Windows 和 Linux x64、macOS x64 和 ARM64、Android ARM64 以及 iOS/iPadOS ARM64 真机。常规构建直接使用目标平台对应的依赖，无需单独下载或编译 Wasmtime。

作者 SDK 将 C++ 编译为标准 wasm32。Windows、macOS、Linux、iOS 和 Android 游戏都使用 Wasmtime 的 `pulley64` 目标。自备的 Wasmtime 必须包含 Cranelift 和 Pulley。前者把 WASM 转成解释器字节码，后者执行字节码。开发者无需为 Mod 开启原生 JIT。

## 可选的发行扩展

将同一次导出生成的 `Dist/ModExtensions_Distribution/` 复制到游戏的 `Plugins/ModExtensions_Distribution/`，在工程中启用 `ModExtensions_Distribution`。两个插件目录平级。仅需基础加载的游戏可以只安装核心。

升级时，使用 `ModFramework` 替换 `.uproject`、其他插件和宿主 SDK 中的旧插件名 `ModRuntime`，重新生成宿主 SDK，移出旧插件副本。把对独立插件 `ModDistributionSteam`、`ModDistributionModio`、`ModDistributionNexus` 的引用改为 `ModExtensions_Distribution`。这三个适配器保留原模块名。将旧的 `ModCookTargets` 数组从 `[ModDistribution]` 移至 `[ModSDK]`。若停用扩展且游戏原先禁止手动放置，请将 `[ModLoader]` 下的 `bLoadAtStartup` 设为 `False`，或由游戏绑定自己的启动来源。

~~~ini
[ModDistribution]
bEnablePlatformDownloads=True
bEnableLocalModPlacement=True
bEnableModImport=True
+EnabledProviders=Workshop
DefaultProvider=Workshop

[ModDistribution.Provider.Workshop]
Type=Steam
LoginMode=Auto
~~~

构建时检测可选的引擎组件。缺少 SteamShared 或 Steamworks SDK 时，扩展不注册 Workshop。没有 OnlineSubsystem 时，mod.io 仍可使用游戏传入的会话。Steam Workshop 适用于 Win64、Linux 和 macOS 客户端，宿主负责初始化 Steam 并分发回调。还可选择 `Modio`、`Nexus`、HTTP 或自定义平台。自定义插件依赖 `ModExtensions_Distribution`，在模块中依赖 `ModDistribution` 并通过 `Mod::Distribution::RegisterProviderFactory` 注册平台。使用 `Auto` 复用平台会话，或使用 `Explicit` 并通过 `SetSession` 或 `SetSessionService` 接入游戏的登录服务。请勿把用户凭据写入配置。

安装、配置方案、`UModImportTask::ImportMod(ModPath)` 和文件选择器桥接接口由 `ModManagement` 提供。传入可读路径、Android 授权的内容 URI 或 Apple 选择器保留的引用。扩展负责刷新手动放入或移出的 Mod，并根据策略向核心提供启动列表。编辑器在线发布使用 `ModPublishing`。

## 配置游戏的 Mod 设置

在游戏编辑器的关卡工具栏中，点击 PIE 播放控件右侧的 **Mod Logo**。选择 **Mod 相关设置** 进入 **项目设置 → 插件 → Mod Framework**，或选择 **问题反馈** 打开 [GitHub Issues](https://github.com/Nelaric/UnrealModFramework/issues)。

两个页面将改动保存到 `Config/DefaultGameMod.ini`。启用发行扩展后，在 **项目设置 → 插件 → Mod Distribution** 的 **启用的分发平台** 中添加实例名后，可展开 **平台实例设置** 配置对应平台。移除实例会保留它的配置节。

升级已有工程时，将 `DefaultGame.ini` 中的 `[ModLoader]`、`[ModDistribution]`、`[ModDistribution.Provider.<实例名>]` 和 `[ModManagement]` 原样移入新文件，保留数组操作符。`[ModExportMetadata]` 保持原位。把 `Config/ModSDK.json` 中的三个字段改写到同一文件的 `[ModSDK]` 节。框架不再读取旧位置的 Mod 设置。

~~~ini
[ModSDK]
PluginName=ExampleModSDK
SDKVersion=1.0.0
NativeNamespace=Example
~~~

这三个字段均可省略。插件名和原生 C++ 命名空间会自动推导，SDK 版本默认为 `0.0.0`。显式版本号须由三段数字组成。修改 SDK 配置后重新构建宿主目标并生成 SDK。UE 的工程 ID、工程版本和打包设置保留在引擎原有配置中。

## 开放能力并接入玩法

在 `Config/DefaultGameMod.ini` 的 `[ModExportMetadata]` 节设置游戏专属选项。例如 `+APIPermissions=ScoreWrite` 添加权限选项。为公开能力发布稳定 ID、权限及受支持的签名。C++ 导出标记位于 `ExportMetadata`。游戏模块应按使用的接口声明 UE 模块依赖。

| 直接使用的接口 | 模块依赖 |
| --- | --- |
| `UModAPIHostSubsystem`、`UModExtensionSubsystem`、Hook、事件、服务、存档和网络握手 | `ModEnv` |
| 游戏 API 注册表、导出类型、对象绑定和权限 | `ModAPI` |
| `IModLoaderModule` 和归档挂载 | `ModLoader` |

`UModAPIHostSubsystem` 和 `UModExtensionSubsystem` 的 C++ 名称保持不变，反射路径分别为 `/Script/ModEnv.ModAPIHostSubsystem` 和 `/Script/ModEnv.ModExtensionSubsystem`。使用 `ExportMetadata.ConfigureExportModule` 的模块会自动获得 `ModEnv` 依赖。游戏代码无需直接初始化 Wasmtime 或两种执行器。

| 导出 | C++ 声明 | 接入方式 |
| --- | --- | --- |
| API | 包含 `ModExportMacros.h` 并用 `MOD_EXPORT_API` 标记公开成员。 | 注册有效提供者。调用在 Game Thread 同步执行。通过 API 签名定义业务结果。 |
| Hook | 用 `MOD_EXPORT_HOOK()` 标记实例成员。函数可以在类内、头文件中内联或在 `.cpp` 中定义。 | 从真实玩法路径调用。`NoPre`、`NoOn` 和 `NoPost` 分别关闭阶段。关闭全部三个阶段时保留原版操作，并从 SDK 省略该 Hook。 |
| Event | 使用 `MOD_EXPORT_EVENT` 标记受支持 World 类型上的发布入口。需要时用 `HostEndpoint` 命名端点。 | 在事实发生时调用发布入口。选择即时分发或在 World Tick 投递。 |

例如，在有 World 身份的反射 Actor 的公开区段声明下列成员，在 `.cpp` 中定义 `ChangeScore`，使其更新并返回分数，然后从玩法中调用。

~~~cpp
MOD_EXPORT_HOOK()
int32 ChangeScore(int32 Delta);
~~~

框架收集工程及已启用的工程插件和外部插件中的蓝图导出。打开 **蓝图Mod导出**，创建独立声明并设置作用域、签名和权限。在 API 实现图中编写实现。将 **Hook Point** 或 **Publish Event** 接入玩法图，并为 Hook 提供原版逻辑。编译并保存资产。导出只收集已保存资产中接通的 Hook 和 Event。移动或重命名时保留已发布的身份。蓝图实例 API 接受标量输入和标量或空返回值。使用生成 SDK 支持的载荷和操作组合。

### 接入 Mod 启动与 World 就绪流程

1. 启动扫描选中的包完成准入且 API 宿主就绪后，框架启动默认的 GameInstance Mod 会话。游戏若显式选择包集合或授权，设置 `bPrepareWorldAtStartup=False`，在准备首个 World 前调用 `UModAPIHostSubsystem::StartExtensionSession` 指定选择。每个持久化 Mod 实例在会话中收到一次加载完成回调。
2. 在 Game Thread 提前登记启动所需的 World 提供者、内容槽和必需的 Patch 锚点。单机默认由 World 子系统的 `OnWorldBeginPlay` 在 GameMode 启动 Actor 之前调用 `UModExtensionSubsystem::Prepare`。宿主使用自定义 World 策略时，在首次受影响的玩法调用前显式准备。要求计划就绪才能开局的游戏，在调用 `Super::StartPlay` 前校验 `IsReady`，并通过 `SetFailureHandler` 或 `GetFailure` 报告错误。C++ Actor 在 `Super::BeginPlay()` 返回后调用需要绑定该 Actor 的初始化 Hook。
3. 多人游戏将握手接入连接准入。登录时校验发行及契约身份，Join 前要求客户端确认就绪计划。加载存档时在应用 World 效果前校验发行物与必需 Mod，并提供 Mod 数据和持久引用的迁移。
4. 关闭时调用 `Stop` 停止接收并排空回调，同时清理游戏持有的引用。GameInstance 的 Mod 状态跨地图保留，进入新 World 后重新获取绑定。全部 World 排空后可以调用 `EndExtensionSession` 结束会话。环境先释放实例，再释放包租约。

API 参考提供可用接入入口及签名。 [API 参考](API/README.zh-CN.md)

为面向 WASM 的 C++20 作者在源类型上导出玩法 API、允许的 Hook 阶段和 Event。MDT 将这些声明生成为相应的 SDK 行为类。例如游戏中的 `AExampleCharacter` 对应作者在 `ExampleCharacter.h` 中继承的 `UExampleCharacter`。游戏端导出名称和签名决定作者可用的行为方法。`FString` 值参数和常量引用参数使用有长度限制的 UTF-8 传输。从 Hook 和 Event 覆写中调用 API 时，适用同一套已发布的 API 契约。

如需提供对象操作，在 `Prepare` 前填写 `FWorldPolicy::NativeObjects`。每个别名对应确切导出的 World `TypeId` 和供自定义授权策略使用的权限 ID。设置弱引用 `Object` 后，WASM SDK 和反射行为类的类型化查找节点都可以使用该别名。设置明确的 `FSoftClassPath` 以加载获准类，包括蓝图类。使用 `bCreate` 授权构造普通 UObject，使用 `bRetain` 授权强引用租约。通过 `bReadOnly` 控制别名是否允许经导出 API 修改对象。使用时校验注册的投影、当前 World 和设置的权限限制。

对于已导出的本地玩家提供者，在 `NativePlayers` 中为其添加别名，指定确切的类型、本地玩家和权限 ID。SDK 的 `FGamePlayer` 使用现有玩家作用域和提供者注册表。玩家或控制器发生变化时撤销原上下文。

World 计划和服务绑定就绪后，宿主向声明了 `OnModWorldReady` 的生命周期实现发送通知。通过导出函数开放游戏操作，只传入必要的对象、别名和值。游戏对象属性不直接投影。World 或玩家发生变化后重新取得对应句柄。

每个注册扩展类直接继承一个 SDK 父类。同一 Mod 可以为同一 SDK 父类提供两个 WASM 实现和两个蓝图实现。每个类有独立实例，分别注册回调。一次 Event 通知所有匹配订阅，游戏对两种语言统一排序。每个 On 包装回调须调用一次续调，下游已提交时禁止重放原操作。

### 发布蓝图行为父类

MDT 使用与 C++ SDK 相同的显式导出契约，在 `GameExport` 中生成具有 UE 反射的 `UModBehavior` 子类。发布匹配的作者 SDK，并在游戏发行版中安装其宿主版本。例如，公开投影 `BP_ThirdPersonCharacter` 在蓝图父类选择器中显示为 **BP_ThirdPersonCharacter Mod Behavior**，在 C++ 中使用 `UBP_ThirdPersonCharacterModBehavior`。继承的覆写作用于兼容的现有游戏角色。打包前，用匹配的作者 SDK Cook Mod 蓝图。 [Mod 作者指南](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#创建-mod-行为蓝图)

## 构建宿主

在每个使用 C++ 导出标记的模块中，把下面一行加到对应 `.Build.cs` 构造函数的末尾。

~~~csharp
ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
~~~

使用 IDE 或 UE 自带的构建脚本构建 Editor 或 Game 目标。UBT 提供当前目标已配置的工程模块和插件模块。框架为这些模块生成绑定，并在 `Intermediate/ModTools/Sources` 下准备编译副本，其中包括各模块 `.Build.cs` 同层的 `.cpp`。

移动端游戏只面向 ARM64 真机。发布 SDK 时，在生成 APK 或 IPA 前对暂存的游戏工程运行发行工具，并将写入 `Content` 的版本信息一并打包。

- Android 使用原始 ARM64 `.so` 的链接凭据，资源文件名为 `ModRuntimeRelease.json`。
- iOS 和 iPadOS 使用执行真机链接的 Mac 生成的链接凭据，资源文件名为 `modruntimerelease.json`。

C++ 自动 Hook 接受非 `const` 的实例成员。参数个数可为零，返回值可为 `void`，各参数和返回值使用各自的 SDK 类型。SDK 无法编码的类型在声明处报错，诊断会标明函数及对应参数或返回类型。

UHT 调用 `ModTool header generate --request GenerationRequest.json` 校验活动 C++ 与已保存蓝图的导出，并准备 C++ Hook 源码。在诊断指出的源码位置修正错误。发行物自动定位 ModTool 和 libclang。可设置 `UMF_MOD_TOOL_EXECUTABLE` 指向本地构建的 ModTool。替换 libclang 时，使用 `UMF_MHT_LIBCLANG` 和 `UMF_MHT_CLANG_RESOURCE_DIR` 指定配套库及资源目录。

需要对声明和选项做词法诊断时，运行 `ModTool header scan --project Game.uproject --metadata-options MetadataOptions.json`。以下命令使用匹配的 Editor，默认将元数据选项写入 `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json`。宿主构建使用生成产物清单。

~~~text
UnrealEditor-Cmd "<game.uproject>" -run=ModExportOptions -unattended
~~~

## 一键生成作者 SDK

1. 在游戏编辑器的关卡工具栏中，点击 PIE 播放控件右侧的 **Mod Logo → 生成 Mod SDK**，等待完成。编辑器保存当前工程并运行一条 `ModTool sdk build-author-sdk` 命令，直接从该工程的源码、资产和插件生成 SDK。完成通知打开 `Saved/ModTools/DevelopmentSDK/<平台>/<插件名>`，该目录可以直接复制。
2. 将该插件目录复制到独立 Mod 工程的 `Plugins/` 下，打开 Mod 工程，在工具栏点击 **打包 Mod**。成品写入 `Saved/PackagedMods/`。

纯 WASM 工程跳过平台选择和 Cook，生成 `<工程名>-<版本>.mod`。使用兼容游戏与 SDK 的玩家可以在下列六个目标上共用这一份文件。

含蓝图或其他 UE 资产时，每次选择一个目标。编辑器按本机 UE 平台支持和 SDK 列出可用项，优先选中当前编辑器对应的目标。iOS 和 iPadOS 需要在 Mac 上 Cook。

| 游戏目标 | 打包请求中的 `cookTarget` | UE Cook 平台 |
| --- | --- | --- |
| Windows PC | `Win64/x64` | Windows |
| Linux PC | `Linux/x64` | Linux |
| Android | `Android/arm64` | Android_ASTC |
| iOS / iPadOS | `IOS/arm64` | IOS |
| macOS Intel | `Mac/x64` | Mac |
| macOS Apple Silicon | `Mac/arm64` | Mac |

例如，同一版本可以分别发布 `Example-1.0.0-Win64-x64.mod` 和 `Example-1.0.0-Android-arm64.mod`。按游戏目标分发对应的文件。混合包的 WASM 和资产一起加载，平台或架构不匹配时整包拒绝。需要固定归档摘要时，为每个目标使用对应文件的 SHA-256。

SDK 的打包程序与导出签名编入编辑器模块。Cook 使用 Mod 自己的资产和临时工作目录。生成的插件可以独立复制，包含公开的 UE 和 C++ SDK 制作接口。

## 安装与准入 Mod 包

启用发行扩展时，`ModManagement` 负责安装清单和启用配置，将选中的路径和版本交给 `ModLoader`。`ModEnv` 在 GameInstance 中固定选择并启动执行器。Mod ID 采用作者工程 `[Mod] Guid` 的 32 位小写数字格式。可用 `+PinnedVersions=<ModId>=<版本>` 选择一个发行版。版本号只用于选择，含 UE 资产时还需批准所选平台文件的 SHA-256。

`.mod` 归档逐项列出实现类 ID、直接 SDK 父类、作用域、执行器、入口和回调。包可以包含 WASM、Cooked 蓝图行为或两者。宿主核对资源目标、归档、玩法契约和授权。任何必需实现准备失败都会拒绝整包计划。

游戏开发者决定玩家可以从哪里下载或导入 Mod、是否启用以及何时加载。在游戏侧完成下载，再在游戏线程调用 `Mod::Loader::IModLoaderModule::Get().LoadPackage(Input, Policy)`。同一次加载只需选择一个输入。下载过程可以在后台进行，加载调用本身是同步的。

| 输入 | 使用方式 |
| --- | --- |
| `const FString&` | 传入游戏可读取的本地 `.mod` 文件路径。 |
| `TConstArrayView<uint8>` | 传入完整的包字节，在调用返回前保持数据有效且不变。 |
| `FArchive&` | 从当前 `Tell()` 位置读取到 `TotalSize()`。流须可读取、可定位，调用期间由加载器独占。读取后恢复原位置，恢复失败时取消挂载。 |

三种入口都接受游戏提供的 `FLoadPolicy`。游戏和 SDK 兼容性由已安装游戏的版本或配置的版本范围决定。凡是含有 Cooked 资源的包，还需匹配宿主平台、架构、UE 构建和 Cooked 后端。未加密的 Cooked 内容须位于各自独立包根。包根或路径冲突会导致准入失败。

游戏也可以使用默认目录发现本地文件。只使用显式加载时，可在游戏的 `[ModLoader]` 配置节设置 `bLoadAtStartup=False`。

| 宿主 | 顶层 `.mod` 文件目录 |
| --- | --- |
| Windows 和 Linux | 实际游戏可执行文件旁的 `Mods/` |
| macOS | `~/Library/Application Support/Epic/<工程名>/Mods/` |
| iOS 和 Android | 游戏可写的 `FPaths::ProjectSavedDir() / TEXT("Mods")` |
| Windows PIE | `<工程>/Binaries/Win64/Mods/` |

Windows PIE 须启用 **Allow Cooked Content in the Editor**。IoStore Editor 使用 `-UsePaks -UseIoStore` 启动。若需加载无版本 Cooked 资产，在 `Config/DefaultEngine.ini` 的 `[ConsoleVariables]` 节加入 `s.AllowUnversionedContentInEditor=1`。

GameInstance 的加载完成回调可以初始化 Mod 自有状态。World 计划负责绑定已发布的 Hook、Event、API、内容槽、Patch 锚点和服务，宿主校验签名、阶段和允许的操作。可在显式加载时设置 `FLoadPolicy::Grants`，也可调用 `StartExtensionSession` 设置会话授权。由首个 World 的显式 `Prepare` 启动会话时，可以同时通过 `FWorldPolicy::Grants` 设置授权。空授权集合只允许无需授权的操作。

在 `Config/DefaultGameMod.ini` 的 `[ModLoader]` 节可以调整包发现、准入和网络兼容性策略。

| 目的 | 设置 |
| --- | --- |
| 关闭启动发现或目录监听 | `bLoadAtStartup=False` 或 `bWatchForChanges=False`。 |
| 选择一个集合并指定必需 Mod | `+EnabledMods=<ModId>` 和 `+RequiredMods=<ModId>`。用 `bEnableAllMods=False` 并保持启用列表为空来选择空集合。 |
| 固定精确归档 | `+PinnedArchives=<ModId>=<归档 SHA-256>`。 |
| 设置归档许可名单 | 使用打包结果中的 `sha256`，为每个批准的归档添加 `+TrustedPackageSha256=<digest>`。名单非空时默认对所有包强制匹配。`bEnforcePackageAllowlist=True` 且名单为空时，所有包都会被拒绝。启用强制匹配时，固定归档也必须在名单中。 |
| 单独控制 Cooked 内容准入 | `bEnforcePackageAllowlist=False` 关闭对所有包的统一名单要求。此时纯 WASM 包无需列入名单。含 Cooked 资源的包（包括蓝图包和混合包）仍须匹配 `TrustedPackageSha256` 或该 Mod 的 `PinnedArchives`，否则加载器会在挂载前返回 `Untrusted`。 |
| 准入注册表不同的兼容目标或获准的等价归档 | 各兼容目标的 `NetworkBaseCompatibilitySha256` 均设置为获准的共同摘要。对于获准的等价 Mod 发行，使用 `+GameplayReleases=<归档 SHA-256>=<ReleaseId>=<兼容性 SHA-256>`。 |

旧原生 Mod 需使用匹配的 SDK 重新构建。把多层 Mod 扩展继承改为直接继承 SDK 类，重新 Cook 受影响的蓝图。宿主不再打开第三方动态库或提供 v0 反射入口。请保留 Cooked 内容准入策略，UE 蓝图可达的引擎函数库、资产加载和资源消耗仍需单独约束。

游戏代码可在开放玩法前于 Game Thread 调用 `IModLoaderModule::LoadPackage` 或 `LoadDirectory`，并处理完成结果。监听目录可发现新包。验证替换版本时启动新进程。

## 验证完整发行

1. 将生成的 SDK 插件复制到独立 Mod 工程的 `Plugins/` 下。用匹配的 Editor 打开，在 `Content/` 下创建资产或地图。
2. 若验证 Event，在工程内容中创建继承 **Mod Instance** 的具体蓝图类。在 **On Mod Register** 中用 **Register Mod Extension** 注册游戏 SDK 的 ID 和匹配的观察回调。在工程根目录保存 `Extensions.json`，写入 `{"schemaVersion":3,"contracts":[{"id":"<published-event-id>"}]}` 并填入实际 ID。SDK 会自动读取声明并补齐签名。在游戏中发布 Event，并确认 Mod 收到它。
3. 点击编辑器工具栏的 **打包 Mod**。含资源时选择一个目标，确认 `Saved/PackagedMods/` 中的文件带有对应平台和架构后缀。纯 WASM 包跳过 Cook，文件名不带平台后缀。出错时查看 `Saved/ModPackaging/<任务>/Editor.log` 和 `Result.json`。
4. 将完整包安装到匹配的暂存游戏。检查准入、资产发现和加载、材质、World 行为、一个未授权或不兼容的场景，以及关闭行为。使用 WASM 和蓝图回调、多人或存档时分别验收。按实际引擎、架构、配置、内容后端及渲染环境记录已验证的发行组合。链接、Cook 和归档检查分别覆盖各自阶段。

作者 SDK 随附独立指南，供编写完整扩展清单及使用回调。 [Mod 作者指南](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)
