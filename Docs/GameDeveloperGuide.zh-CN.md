<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](GameDeveloperGuide.md) | 简体中文

# 游戏开发者指南

[文档首页](README.zh-CN.md) · [首次接入](GettingStarted/GameDeveloper.zh-CN.md) · [配置参考](Reference/Configuration.zh-CN.md) · [常见问题](FAQ.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

游戏负责定义操作、规则和发行版本。UMF 从游戏公开的能力生成 SDK，并让获准的实现作用于当前游戏对象。建议先在单机 World 接通一个操作，再按需接入内容、多人或发行平台。

[安装](#安装-modframework) · [导出](#开放能力并接入玩法) · [SDK](#一键生成作者-sdk) · [加载](#安装与准入-mod-包) · [World](#world) · [存档与联机](#存档与多人游戏) · [分发](#可选的发行扩展) · [发行](#发行)

## 安装 ModFramework

使用具有可构建 Editor 和 Game 目标的 UE C++ 游戏工程。接入宿主后可以在蓝图中制作导出。即使玩法写在图表中，源码插件、UHT 导出器和宿主绑定仍需 UE 构建工具链。开发基线为 UE 5.6.1。选择宿主前请看[兼容性](Compatibility.zh-CN.md)。

**从发行包安装**时，按构建机选择[已发布的压缩包](https://github.com/Nelaric/UnrealModFramework/releases)。单平台包保留本机依赖，需其他目标库时使用对应的 `-Full` 包。两者的 `Tools/` 下均只有一份宿主可执行工具。源码发行包包含插件源码。以下命令以完整仓库检出为前提。

**从仓库安装**时，在仓库根目录依次执行本机对应的两条命令。

| 构建平台 | C++20 工具链 | 构建 ModTool | 导出发行物 |
| --- | --- | --- | --- |
| Windows x64 | MSVC 和 Windows SDK | `.\UnrealPlugins\ModFramework\Tools\Build.bat` | `.\Scripts\GetDevelopmentPlugin.bat` |
| Linux x64 | GNU C++ | `sh UnrealPlugins/ModFramework/Tools/Build.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |
| macOS x64 / ARM64 | Xcode 或命令行工具中的 AppleClang | `sh UnrealPlugins/ModFramework/Tools/Build.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |

构建脚本使用仓库内的 CMake 4.4.5 命令行程序和宿主机的 C++20 工具链，将 ModTool 构建到 `UnrealPlugins/ModFramework/Tools/build/ModTool/`。UHT 直接使用 `UnrealPlugins/ModFramework/Tools/ThirdParty/libclang/` 下的 libclang 21.1.8 和共用资源头。两项依赖均可离线使用。导出命令将插件写入 `UnrealPlugins/ModFramework/Intermediate/Dist/ModFramework/`，仅携带当前宿主所需的 CMake 和 libclang。游戏目标平台可以与构建宿主不同。

将完整的 `ModFramework/` 文件夹复制到 `<游戏>/Plugins/ModFramework/`。在 `.uproject` 或插件设置中启用 `ModFramework`。确保 UE 只发现一份安装。开发导出包的工具位于 `Tools/build/ModTool/`。自定义 Wasmtime 构建见[依赖指南](../UnrealPlugins/ModFramework/ThirdParty/Wasmtime/README.zh-CN.md)。

在每个使用 C++ 导出标记的模块中，把下面一行加到对应 `.Build.cs` 构造函数的末尾。

~~~csharp
ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
~~~

该调用会公开依赖 `ExportMetadata`，按需链接 `ModAPI` 和 `ModEnv`，并将模块登记到生成源码副本的流程中。使用工具栏前先构建 Development Editor 目标。若游戏公共头文件直接使用其他模块的类型，请补充公开依赖。

| 直接使用的接口 | 模块依赖 |
| --- | --- |
| `UModAPIHostSubsystem`、`UModExtensionSubsystem`、Hook、事件、服务、存档和网络握手 | `ModEnv` |
| 游戏 API 注册表、导出类型、对象绑定和权限 | `ModAPI` |
| `IModLoaderModule` 和归档挂载 | `ModLoader` |

## 配置游戏的 Mod 设置

在游戏编辑器的关卡工具栏中，点击 **Mod Logo**。选择 **Mod 相关设置** 进入 **项目设置 → 插件 → Mod Framework**，或选择 **问题反馈** 打开 [GitHub Issues](https://github.com/Nelaric/UnrealModFramework/issues)。

两个页面将改动保存到 `Config/DefaultGameMod.ini`。启用发行扩展后，在 **项目设置 → 插件 → Mod Distribution** 的 **启用的分发平台** 中添加实例名后，可展开 **平台实例设置** 配置对应平台。移除实例会保留它的配置节。

游戏在 `Config/DefaultGameMod.ini` 中配置 `[ModSDK]`、`[ModExportMetadata]` 和 `[ModLoader]`。`ProjectID`、`ProjectVersion` 和 UE 打包设置保留在 `Config/DefaultGame.ini`。分发 SDK 前确定稳定的游戏版本。可按下例命名 SDK。

~~~ini
[ModSDK]
PluginName=ScoreGameModSDK
SDKVersion=1.0.0
NativeNamespace=ScoreGame
~~~

这三个字段均可省略。插件名和原生 C++ 命名空间会自动推导，SDK 版本默认为 `0.0.0`。显式版本号须由三段数字组成。修改 SDK 配置后重新构建宿主目标并生成 SDK。UE 的工程 ID、工程版本和打包设置保留在引擎原有配置中。

## 开放能力并接入玩法

在 `Config/DefaultGameMod.ini` 的 `[ModExportMetadata]` 节设置游戏专属选项。例如 `+APIPermissions=ScoreWrite` 添加权限选项。为公开能力发布稳定 ID、权限及受支持的签名。C++ 导出标记位于 `ExportMetadata`。游戏模块应按使用的接口声明 UE 模块依赖。

| 导出 | C++ 声明 | 接入方式 |
| --- | --- | --- |
| API | 包含 `ModExportMacros.h` 并用 `MOD_EXPORT_API` 标记公开成员。 | 使用回调源或注册有效提供者。调用在 Game Thread 同步执行。通过 API 签名定义业务结果。 |
| Hook | 用 `MOD_EXPORT_HOOK()` 标记实例成员。函数可以在类内、头文件中内联或在 `.cpp` 中定义。 | 从真实玩法路径调用。`NoPre`、`NoOn` 和 `NoPost` 分别关闭阶段。关闭全部三个阶段时保留原版操作，并从 SDK 省略该 Hook。 |
| Event | 使用 `MOD_EXPORT_EVENT` 标记受支持 World 类型上的发布入口。需要时用 `HostEndpoint` 命名端点。 | 在事实发生时调用发布入口。选择即时分发或在 World Tick 投递。 |

### C++

在[计分板示例](GettingStarted/GameDeveloper.zh-CN.md)中，将下列声明放在反射 Actor `AScoreBoard` 的公开区段。在生成头文件前包含 `ModExportMacros.h`。在所属模块中实现两个成员，等 `Super::BeginPlay()` 返回后调用 `ChangeScore`。

~~~cpp
MOD_EXPORT_API()
int32 GetScore() const;

MOD_EXPORT_HOOK(NoPre, NoOn)
int32 ChangeScore(int32 Delta);
~~~

`Hook_PostChangeScore` 观察成功的操作。生成的行为可在当前来源上调用 `GetScore()`。要限制某项操作，先将权限加入 `APIPermissions`，再为 API 标记权限，例如 `MOD_EXPORT_API(Permissions = (ScoreWrite))`。实际授权在准入或会话启动时指定。使用 `MOD_EXPORT_CLASS` 批量选择时需审查开放范围，默认 `ExportPublic`，`ExportPrivate` 需显式指定，字段不参与导出。

C++ 自动 Hook 接受非 `const` 的实例成员。参数个数可为零，返回值可为 `void`，各参数和返回值使用各自的 SDK 类型。SDK 无法编码的类型在声明处报错，诊断会标明函数及对应参数或返回类型。

跨语言接口优先使用定宽标量。公开 C++ API 可接收按值或常量引用传递的有界 UTF-8 `FString` 输入，以及受支持的对象投影。对象身份保持不透明，只在调用方需要时开放相应视图。不受支持的返回值、重载及名称歧义以生成器诊断为准。

若还需单独通知，可在 Actor 上声明 World Event。下例展示显式端点的声明形式。包含 `ModExtension.h`，将生成的发布入口接入玩法改分逻辑，端点保存在源对象中。

~~~cpp
MOD_EXPORT_EVENT(HostEndpoint = ScoreEndpoint, PublishRule = NextTick)
void ScoreChanged(int32 Value);

private:
Mod::Extension::FEndpoint ScoreEndpoint;
~~~

需要同步完成分发时用 `Immediate`。使用 `NextTick` 时保持源对象有效并处理队列上限。Event 声明默认使用 Server 权威策略。[分发语义](Design.zh-CN.md#分发-hook-与-event)

### 蓝图

框架收集工程及已启用的工程插件和外部插件中的蓝图导出。打开 **蓝图Mod导出**，创建独立声明并设置作用域、签名和权限。在 API 实现图中编写实现。将 **Hook Point** 或 **Publish Event** 接入玩法图，并为 Hook 提供原版逻辑。编译并保存资产。导出只收集已保存资产中接通的 Hook 和 Event。移动或重命名时保留已发布的身份。蓝图实例 API 接受标量输入和标量或空返回值。使用生成 SDK 支持的载荷和操作组合。

## 构建宿主

使用 IDE 或 UE 自带的构建脚本构建 Editor 或 Game 目标。UBT 提供当前目标已配置的工程模块和插件模块。框架为这些模块生成绑定，并在 `Intermediate/ModTools/Sources` 下准备编译副本，其中包括各模块 `.Build.cs` 同层的 `.cpp`。

UHT 调用 `ModTool header generate --request GenerationRequest.json` 校验活动 C++ 与已保存蓝图的导出，并准备 C++ Hook 源码。在诊断指出的源码位置修正错误。发行物自动定位 ModTool 和 libclang。可设置 `UMF_MOD_TOOL_EXECUTABLE` 指向本地构建的 ModTool。替换 libclang 时，使用 `UMF_MHT_LIBCLANG` 和 `UMF_MHT_CLANG_RESOURCE_DIR` 指定配套库及资源目录。

需要对声明和选项做词法诊断时，运行 `ModTool header scan --project Game.uproject --metadata-options MetadataOptions.json`。以下命令使用匹配的 Editor，默认将元数据选项写入 `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json`。宿主构建使用生成产物清单。

~~~text
UnrealEditor-Cmd "<game.uproject>" -run=ModExportOptions -unattended
~~~

## 一键生成作者 SDK

1. 在游戏编辑器的关卡工具栏中，点击 **Mod Logo → 生成 Mod SDK**，等待完成。编辑器保存当前工程并运行一条 `ModTool sdk build-author-sdk` 命令，直接从该工程的源码、资产和插件生成 SDK。完成通知打开 `Saved/ModTools/DevelopmentSDK/<平台>/<插件名>`，该目录可以直接复制。
2. 将该插件目录复制到独立 Mod 工程的 `Plugins/` 下，打开 Mod 工程，在工具栏点击 **打包Mod**。成品写入 `Saved/PackagedMods/`。

通过通知选取**完整**输出目录。`Manifest.json` 记录 Editor 身份、签名及 `wasmSdkGenerated`、`wasmToolchainIncluded`、`blueprintBehaviorsBuilt` 等能力。可由工具准备 WASI SDK 33，也可将 `WASI_SDK_PATH` 指向解压后的安装目录。生成 SDK 这一环节无法证明打包游戏能加载成品。

### 发布蓝图行为父类

作者插件提供具有反射的 `GameExport` 模块。`AScoreBoard` 对应 **ScoreBoard Mod Behavior** 和 `ScoreBoard.h` 中的 `UScoreBoardModBehavior`。WASM SDK 将该类名作为自身表示类型的别名。蓝图投影保留完整名称，例如 `BP_ScoreBoard.h`。接收 Cooked 行为前，确认游戏包含匹配的宿主类。版本化包单独提供宿主变体，工具栏输出供作者使用。[发行步骤](Reference/Tools.zh-CN.md) · [Mod 作者指南](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#创建-mod-行为蓝图)

## 安装与准入 Mod 包

加载器默认扫描顶层 `.mod` 文件。绑定了 `StartupPackageSource()` 时优先使用它，即使它返回空列表，也会跳过本地启动开关与目录监听。只希望手动加载时，关闭 `bLoadAtStartup` 并确保没有启动来源提供路径。

| 宿主 | 顶层 `.mod` 文件目录 |
| --- | --- |
| Windows 和 Linux | 实际游戏可执行文件旁的 `Mods/` |
| macOS 打包游戏 | `FPlatformProcess::UserSettingsDir() / <游戏工程名> / Mods` |
| iOS / iPadOS | `FPaths::ProjectSavedDir() / TEXT("Mods")` |
| Android | `FPaths::ProjectPersistentDownloadDir() / TEXT("Mods")` |
| Windows PIE | `<游戏>/Binaries/Win64/Mods/` |

Windows PIE 加载 **Cooked 内容**时启用 **Allow Cooked Content in the Editor**。Pak 使用 `-UsePaks`，IoStore 使用 `-UsePaks -UseIoStore`。若需加载无版本 Cooked 资产，在 `Config/DefaultEngine.ini` 的 `[ConsoleVariables]` 中设置 `s.AllowUnversionedContentInEditor=1`。纯 WASM 包跳过容器挂载。

启用发行扩展时，`ModManagement` 负责安装清单和启用配置，将选中的路径和版本交给 `ModLoader`。`ModEnv` 在 GameInstance 中固定选择并启动执行器。Mod ID 采用作者工程 `[Mod] Guid` 的 32 位小写十六进制数字格式。可用 `+PinnedVersions=<ModId>=<版本>` 选择一个发行版。版本号只用于选择，含 UE 资产时还需批准所选平台文件的 SHA-256。

`.mod` 归档逐项列出实现类 ID、直接 SDK 父类、作用域、执行器、入口和回调。包可以包含 WASM、Cooked 蓝图行为或两者。宿主核对资源目标、归档、玩法契约和授权。任何必需实现准备失败都会拒绝整包计划。

游戏开发者决定玩家可以从哪里下载或导入 Mod、是否启用以及何时加载。在游戏侧完成下载，再在游戏线程调用 `Mod::Loader::IModLoaderModule::Get().LoadPackage(Input, Policy)`。同一次加载只需选择一个输入。下载过程可以在后台进行，加载调用本身是同步的。

| 输入 | 使用方式 |
| --- | --- |
| `const FString&` | 传入游戏可读取的本地 `.mod` 文件路径。 |
| `TConstArrayView<uint8>` | 传入完整的包字节，在调用返回前保持数据有效且不变。 |
| `FArchive&` | 从当前 `Tell()` 位置读取到 `TotalSize()`。流须可读取、可定位，调用期间由加载器独占。读取后恢复原位置，恢复失败时取消挂载。 |

三种入口都接受游戏提供的 `FLoadPolicy`。游戏和 SDK 兼容性由已安装游戏的版本或配置的版本范围决定。凡是含有 Cooked 资源的包，还需匹配宿主平台、架构、Cook 平台、UE 补丁版本和内容后端。未加密的 Cooked 内容须位于各自独立包根。包根或路径冲突会导致准入失败。

显式加载单个包时，在游戏线程将游戏选定的路径和策略传入下例。加载依赖集合时用 `LoadPackageSet` 一次传入所有路径，逐项检查结果。保持策略与启动时一致。代码中默认构造的策略不会自行读取 INI。

~~~cpp
#include "ModLoader.h"

bool LoadSelectedMod(const FString& Path, const Mod::Loader::FLoadPolicy& Policy)
{
    const auto Result = Mod::Loader::IModLoaderModule::Get().LoadPackage(Path, Policy);
    if (!Result.IsSuccess())
    {
        UE_LOG(LogTemp, Warning, TEXT("Mod load failed (%d) %s"),
               static_cast<int32>(Result.Error), *Result.Detail);
        return false;
    }
    return true;
}
~~~

通过 `GetStartupResults()` 获取启动诊断。目录监听可发现新包，活动会话固定已选集合，替换版本可能需要新进程。另见[选择配置](Reference/Configuration.zh-CN.md)、[审批规则](Security.zh-CN.md)和[加载错误](Troubleshooting.zh-CN.md)。

## World

### 接入 Mod 启动与 World 就绪流程

1. 启动扫描选中的包完成准入且 API 宿主就绪后，框架启动默认的 GameInstance Mod 会话。游戏若显式选择包集合或授权，设置 `bPrepareWorldAtStartup=False`，在准备首个 World 前调用 `UModAPIHostSubsystem::StartExtensionSession` 指定选择。每个持久化 Mod 实例在会话中收到一次加载完成回调。
2. 在 Game Thread 提前登记启动所需的 World 提供者、内容槽和必需的 Patch 锚点。单机默认由 World 子系统的 `OnWorldBeginPlay` 在 GameMode 启动 Actor 之前调用 `UModExtensionSubsystem::Prepare`。宿主使用自定义 World 策略时，在首次受影响的玩法调用前显式准备。要求计划就绪才能开局的游戏，在调用 `Super::StartPlay` 前校验 `IsReady`，并通过 `SetFailureHandler` 或 `GetFailure` 报告错误。C++ Actor 在 `Super::BeginPlay()` 返回后调用需要绑定该 Actor 的初始化 Hook。
3. 多人游戏将握手接入连接准入。登录时校验发行及契约身份，Join 前要求客户端确认就绪计划。加载存档时在应用 World 效果前校验发行物与必需 Mod，并提供 Mod 数据和持久引用的迁移。
4. 关闭时调用 `Stop` 停止接收并排空回调，同时清理游戏持有的引用。GameInstance 的 Mod 状态跨地图保留，进入新 World 后重新获取绑定。全部 World 排空后可以调用 `EndExtensionSession` 结束会话。环境先释放实例，再释放包租约。

### 提供者与权限

回调可使用已绑定的源对象。提供独立 World 提供者时，用符合导出类型的有效对象调用 `UModAPIHostSubsystem::RegisterWorldProvider(TypeId, Instance)`。检查 `IsSuccess()`，保留返回的 `FRegistration` 并维持对象生命周期。两个子系统的反射路径是 `/Script/ModEnv.ModAPIHostSubsystem` 和 `/Script/ModEnv.ModExtensionSubsystem`。

如需提供对象操作，在 `Prepare` 前填写 `FWorldPolicy::NativeObjects`。每个别名对应确切导出的 World `TypeId` 和供自定义授权策略使用的权限 ID。设置弱引用 `Object` 后，WASM SDK 和反射行为类的类型化查找节点都可以使用该别名。设置明确的 `FSoftClassPath` 以加载获准类，包括蓝图类。使用 `bCreate` 授权构造普通 UObject，使用 `bRetain` 授权强引用租约。通过 `bReadOnly` 控制别名是否允许经导出 API 修改对象。使用时校验注册的投影、当前 World 和设置的权限限制。

对于已导出的本地玩家提供者，在 `NativePlayers` 中为其添加别名，指定确切的类型、本地玩家和权限 ID。SDK 的 `FGamePlayer` 使用现有玩家作用域和提供者注册表。玩家或控制器发生变化时撤销原上下文。

`FLoadPolicy::Grants` 空映射允许已发布能力，非空映射在加载时将未列出的 Mod 限制为空权限集。会话覆盖按 Mod 显式设置。启用第三方包前请阅读[授权优先级](Security.zh-CN.md)。

### 内容、Patch 与服务

1. **内容**在 `Prepare` 前配置 `Mod::Extension::FContentSlot` 的资产类、原版条目和允许的操作，调用 `DefineContentSlot` 注册。SDK 指南的 `Badges` 示例接受 `UTexture2D`，允许提供新内容。就绪后在 UI 选图处调用 `ResolveContent(TEXT("Badges"), TEXT("HighScore"))`。先区分 `Status` 的 `Available`、`Disabled`、`Missing`，再使用 `Path`。显示时保留 UE 引用，可用 `Candidates` 和 `bUsedFallback` 解释选择结果。
2. **Patch** 用 `RegisterAnchor` 注册锚点及其关卡、变换、权限和允许的效果，限制 Actor 生成、组件挂接和数据注册。通过 `ResolvePatchData` 读取已注册数据。关卡移除时移除锚点。Actor 和组件效果要求权威端。
3. **服务**需先发布受支持的服务类型。提供者声明服务，在 **On Mod Register** 中注册或由 Patch Actor 提供。消费者指定提供者 GUID 和兼容版本，随后在 **On Mod Bind** 获取服务，换图后重新获取。

例如，游戏可在准备 World 前开放一个可选纹理槽。调用时检查返回值，处理定义被拒绝的情况。

~~~cpp
#include "Engine/Texture2D.h"
#include "ModExtensionSubsystem.h"

bool DefineBadgeSlot(UModExtensionSubsystem& Extensions)
{
    Mod::Extension::FContentSlot Slot;
    Slot.AssetType = UTexture2D::StaticClass();
    Slot.bAllowProvide = true;
    Slot.bRequired = false;
    Slot.bLoadOnDemand = true;
    return Extensions.DefineContentSlot(TEXT("Badges"), MoveTemp(Slot));
}
~~~

每个 World 在游戏线程声明一次。必需槽位不能按需加载。配套的[作者声明](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#声明并绑定扩展)提供新 ID。受限 Mod 需要 `Content.Badges` 权限。若要替换原版条目，请开启 `bAllowReplace` 并为该 ID 提供默认项。若替换依赖方提供的条目，还需开启 `bAllowReplaceProvided` 并将提供者列为必需依赖。

只打包有权分发的资产。游戏内容通过稳定 ID、槽位或获准别名开放，并将对应的基础资产随游戏 Cook。SDK 生成传递公开契约，不会自动导出全部游戏资产。Mod 资产来自作者工程，挂载到 `/Mod_<guid>/`。

## 存档与多人游戏

游戏通过 `Mod::Extension::FModExtensionSave` 管理快照。在就绪 World 中调用 `Capture`，用 `WriteNewFile` 写新文件并保留旧槽。用 `ReadFile` 读取，调用 `GetMissingMods` 确认缺失依赖，在准备下一个 World 前选包。借助 `FWorldPolicy::ValidatePreparation` 完成存档准入，在 `StageSavedState` 中迁移副本，再应用效果。`FModSavePolicy` 提供数据块版本、逐步迁移、引用校验及旧发行版例外策略。保留可选块，缺少必需数据时拒绝加载。WASM 字段归档本身不会写入游戏存档。

联机时显式准备 World，并在游戏线程接入 `Mod::Extension::FModNetworkHandshake`。

1. 客户端登录时附带 `MakeLoginOption` 结果。就绪服务端在 Welcome 前调用 `VerifyLogin` 和 `SendPlan`。
2. 待处理连接调用 `ReceivePlan` 并检查错误，使用 `GetExpectedPlan` 核对对端与地图，将摘要传给 `FWorldPolicy::ExpectedGameplayDigest`。
3. 就绪后调用 `ConfirmPlan`。仅当 `ReceiveAcknowledgment` 识别确认消息且 `bAccepted` 为真时允许 Join。完成或失败后 `Reset` 待处理状态。游戏负责复制及重连。

## 可选的发行扩展

将同一发行包或开发导出 `Dist/` 目录中的 `ModExtensions_Distribution/` 复制到游戏的 `Plugins/ModExtensions_Distribution/`，在工程中启用 `ModExtensions_Distribution`。两个插件目录平级。仅需基础加载的游戏可以只安装核心。

假设游戏平台具备 Steam 服务，可在 `Config/DefaultGameMod.ini` 使用以下示例配置。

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

## 发行

1. 确定游戏身份和 API 契约。用匹配的宿主产物生成版本化包。将 `Host/Plugins/<插件>/` 中的插件装进游戏并启用，重新构建并验证包含该运行时的最终 Game 链接。作者变体单独分发。
2. 按目标 Pak 或 IoStore 后端打包 Development 或 Shipping 游戏，保留原始链接回执、暂存工程和 `Releases/<版本>/<Cook 平台>/AssetRegistry.bin`。让发行目录版本与游戏项目版本一致。
3. 通过 [ModTool 发行流程](Reference/Tools.zh-CN.md)生成发行元数据和独立 SDK。将元数据随游戏发行。向作者提供匹配的 Editor、目标信息、权限、安装规则及示例触发方法。

移动端游戏只面向 ARM64 真机。发布 SDK 时，在生成 APK 或 IPA 前对暂存的游戏工程运行发行工具，并将写入 `Content` 的版本信息一并打包。

- Android 使用原始 ARM64 `.so` 的链接凭据，资源文件名为 `ModRuntimeRelease.json`。
- iOS 和 iPadOS 使用执行真机链接的 Mac 生成的链接凭据，资源文件名为 `modruntimerelease.json`。

纯 WASM 无 Cook 目标。含蓝图等资产时，为每个目标分别 Cook、打包并批准各自的归档摘要。参见[目标矩阵](Compatibility.zh-CN.md)。

## 验证完整发行

1. 将生成的 SDK 插件复制到独立 Mod 工程的 `Plugins/` 下。用匹配的 Editor 打开，在 `Content/` 下创建资产或地图。
2. 若验证 Event，在工程内容中创建继承 **Mod Instance** 的具体蓝图类。在 **On Mod Register** 中用 **Register Mod Extension** 注册游戏 SDK 的 ID 和匹配的观察回调。在工程根目录保存 `Extensions.json`，写入 `{"schemaVersion":3,"contracts":[{"id":"<published-event-id>"}]}` 并填入实际 ID。SDK 会自动读取声明并补齐签名。在游戏中发布 Event，并确认 Mod 收到它。
3. 点击编辑器工具栏的 **打包Mod**。含资源时选择一个目标，确认 `Saved/PackagedMods/` 中的文件带有对应平台和架构后缀。纯 WASM 包跳过 Cook，文件名不带平台后缀。出错时查看 `Saved/ModPackaging/<任务>/Editor.log` 和 `Result.json`。
4. 将完整包安装到匹配的暂存游戏。检查准入、资产发现和加载、材质、World 行为、一个未授权或不兼容的场景，以及关闭行为。使用 WASM 和蓝图回调、多人或存档时分别验收。按实际引擎、架构、配置、内容后端及渲染环境记录已验证的发行组合。链接、Cook 和归档检查分别覆盖各自阶段。

作者 SDK 随附独立指南，供编写完整扩展清单及使用回调。 [Mod 作者指南](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)
