<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](GameDeveloperGuide.md) | 简体中文

# 游戏开发者指南

[文档首页](README.zh-CN.md) · [首次接入](GettingStarted/GameDeveloper.zh-CN.md) · [配置参考](Reference/Configuration.zh-CN.md) · [常见问题](FAQ.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

游戏方掌握操作定义、业务规则和发行节奏；UMF 根据游戏公开的能力生成 SDK，并让通过准入的 Mod 实现作用在真实游戏对象上。建议先在单机 World 里打通一个操作，等有实际需求后再接入 Cooked 内容、多人联机或分发平台。

[安装](#安装-modframework) · [导出](#开放能力并接入玩法) · [SDK](#一键生成作者-sdk) · [加载](#安装与准入-mod-包) · [World](#world) · [运行时绑定](#运行时绑定) · [存档与联机](#存档与多人游戏) · [分发](#可选的发行扩展) · [发行](#发行)

## 安装 ModFramework

你需要一个 Editor 和 Game 目标都能正常编译的 UE C++ 游戏工程。即使玩法本身主要用蓝图写，源码插件、UHT 导出器和宿主绑定依然依赖 UE C++ 构建工具链（接入宿主之后就可以在蓝图里制作导出了）。当前开发基线是 UE 5.6.1，选定构建环境前先看一遍[兼容性](Compatibility.zh-CN.md)。

**从发行包安装**：按当前构建机去[发行页](https://github.com/Nelaric/UnrealModFramework/releases)下载对应压缩包。单平台包只带本机依赖，需要其他目标平台的库则下载 `-Full` 版本；两者在 `Tools/` 下都只含一份本机可执行工具。源码包提供原始插件源码。下面两条命令默认基于完整仓库检出执行。

**从仓库安装**：在仓库根目录依次跑本机对应的两条命令：

| 构建平台 | C++20 工具链 | 构建 ModTool | 导出发行物 |
| --- | --- | --- | --- |
| Windows x64 | MSVC 和 Windows SDK | `.\UnrealPlugins\ModFramework\Tools\Build.bat` | `.\Scripts\GetDevelopmentPlugin.bat` |
| Linux x64 | GNU C++ | `sh UnrealPlugins/ModFramework/Tools/Build.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |
| macOS x64 / ARM64 | Xcode 或命令行工具中的 AppleClang | `sh UnrealPlugins/ModFramework/Tools/Build.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |

构建脚本会用仓库自带的 CMake 4.4.5 和本机 C++20 工具链，把 ModTool 编译到 `UnrealPlugins/ModFramework/Tools/build/ModTool/`；UHT 则直接从 `UnrealPlugins/ModFramework/Tools/ThirdParty/libclang/` 加载 libclang 21.1.8 及共用资源头，两项依赖都能离线使用。导出脚本把插件输出到 `UnrealPlugins/ModFramework/Intermediate/Dist/ModFramework/`，只打包当前构建宿主的 CMake 和 libclang，不过游戏的目标平台仍然可以和构建宿主机不同。

把整个 `ModFramework/` 目录拷到 `<游戏>/Plugins/ModFramework/`，并在 `.uproject` 或插件设置里启用它，注意不要让 UE 同时扫到两份副本。开发导出包里的工具位于 `Tools/build/ModTool/`。如果需要自定义构建 Wasmtime，请看[依赖指南](../UnrealPlugins/ModFramework/ThirdParty/Wasmtime/README.zh-CN.md)。

在每个用到 C++ 导出标记的模块里，把下面这行加到对应 `.Build.cs` 构造函数的末尾：

~~~csharp
ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
~~~

这会自动添加对 `ExportMetadata` 的公开依赖、按需链接 `ModAPI` 与 `ModEnv`，并把该模块加入生成源码副本的流程。使用编辑器工具栏前请先编一遍 Development Editor 目标；如果游戏公开头文件直接暴露了其他模块的类型，别忘了补上对应的公开依赖。

| 直接使用的接口 | 模块依赖 |
| --- | --- |
| `UModAPIHostSubsystem`、`UModExtensionSubsystem`、Hook、事件、服务、存档和网络握手 | `ModEnv` |
| 游戏 API 注册表、导出类型、对象绑定和权限 | `ModAPI` |
| `IModLoaderModule` 和归档挂载 | `ModLoader` |

## 配置游戏的 Mod 设置

在关卡编辑器工具栏的 **Mod Logo** 菜单中，选择 **Mod 相关设置**打开 **项目设置 → Mod Framework → 1. SDK 生成**，选择 **问题反馈**前往 [GitHub Issues](https://github.com/Nelaric/UnrealModFramework/issues)。

**Mod Framework** 栏目按功能分为 **1. SDK 生成**、**2. API 与事件导出**和 **3. 启动与加载**。**实验性**始终排在最后。所有页面的修改都会写入 `Config/DefaultGameMod.ini`。

启用发行扩展后会增加五个页面。在 **4. 分发平台** 的 **启用的分发平台** 中添加实例名，再展开 **平台实例设置**填写参数。移除实例名时保留原有配置节。平台下载开关位于 **5. 获取与安装**。其余三个页面为 **6. 更新与版本**、**7. 配置方案与整合包**和 **8. 联机同步**。

`Config/DefaultGameMod.ini` 负责 `[ModSDK]`、`[ModExportMetadata]` 和 `[ModLoader]`，`ProjectID`、`ProjectVersion` 以及 UE 常规打包配置仍放在 `Config/DefaultGame.ini`。发布 SDK 前先确定好稳定的游戏版本号。下面是可以给 SDK 自定义命名的配置示例：

~~~ini
[ModSDK]
PluginName=ScoreGameModSDK
SDKVersion=1.0.0
NativeNamespace=ScoreGame
~~~

这三个字段都不是必填的：插件名和原生 C++ 命名空间会自动推导，`SDKVersion` 默认是 `0.0.0`（手动填写时必须是三段数字）。改完这些字段后，重新编译宿主目标并重新生成 SDK。UE 的工程 ID、工程版本和打包配置继续留在引擎原本的位置即可。

## 开放能力并接入玩法

项目自定义的导出选项写在 `Config/DefaultGameMod.ini` 的 `[ModExportMetadata]` 下，比如 `+APIPermissions=ScoreWrite` 会新增一个权限名。给对外开放的能力定好稳定的 ID、权限和受支持的签名。C++ 导出宏由 `ExportMetadata` 提供，游戏模块按实际调用的接口声明对应 UE 模块依赖即可。

| 导出 | C++ 声明 | 接入方式 |
| --- | --- | --- |
| API | 包含 `ModExportMacros.h`，用 `MOD_EXPORT_API` 标记公开成员。 | 作用在回调源对象或已注册的存活提供者上；调用在 Game Thread 同步执行，业务返回值直接通过 API 签名表达。 |
| Hook | 用 `MOD_EXPORT_HOOK()` 标记实例成员；函数可以写在类内、头文件内联或 `.cpp` 中。 | 从真实玩法路径调用。`NoPre`、`NoOn`、`NoPost` 分别关闭对应阶段；三个全关会保留原函数逻辑，并从 SDK 里省掉这个 Hook。 |
| Event | 在受支持的 World 类型上用 `MOD_EXPORT_EVENT` 标记发布入口，需要时用 `HostEndpoint` 指定端点名。 | 在事件发生时调用发布入口，可选择立即分发或在下一个 World Tick 投递。 |

### C++

延续[计分板示例](GettingStarted/GameDeveloper.zh-CN.md)，把下面两段声明放到反射 Actor `AScoreBoard` 的 `public` 区域，注意在 `.generated.h` 之前包含 `ModExportMacros.h`。在所属模块里实现这两个成员，并在 `Super::BeginPlay()` 返回后调用 `ChangeScore`：

~~~cpp
MOD_EXPORT_API()
int32 GetScore() const;

MOD_EXPORT_HOOK(NoPre, NoOn)
int32 ChangeScore(int32 Delta);
~~~

`Hook_PostChangeScore` 会在改分成功后触发，生成的行为类可以直接在当前源对象上调用 `GetScore()`。如果想给某个操作加上权限限制，先把权限名写进 `APIPermissions`，再在声明里标注，例如 `MOD_EXPORT_API(Permissions = (ScoreWrite))`，具体放行在准入或会话启动时配置。用 `MOD_EXPORT_CLASS` 做批量导出时记得核对范围：默认是 `ExportPublic`，`ExportPrivate` 需要显式开启，成员变量本身不会被导出。

C++ 自动 Hook 支持非 `const` 实例成员，参数可以有任意个（包括零个），返回值可以是 `void` 或任意 SDK 可编码类型。遇到不支持的类型时，编译器会在声明处报错，直接指明函数名和出问题的参数或返回类型。

跨语言契约尽量用定宽标量。公开的 C++ API 也支持按值或 `const` 引用传入有界 UTF-8 `FString`，以及受支持的对象投影。对象身份保持不透明，只在调用方真的需要时才开放投影视图。不支持的返回值、重载或命名歧义以生成器诊断为准。

如果除了 Hook 之外还想单独发通知，可以在 Actor 上声明一个 World Event。下面是带显式端点的写法——包含 `ModExtension.h`，在玩法改分时调用生成的发布入口，端点直接作为成员保存在源对象里：

~~~cpp
MOD_EXPORT_EVENT(HostEndpoint = ScoreEndpoint, PublishRule = NextTick)
void ScoreChanged(int32 Value);

private:
Mod::Extension::FEndpoint ScoreEndpoint;
~~~

要求同步投递完就用 `Immediate`；选 `NextTick` 时注意保证源对象存活并留意队列上限。Event 声明默认只在权威端（Server）生效，细节见[分发语义](Design.zh-CN.md#分发-hook-与-event)。

### 蓝图

框架会自动收集当前工程以及已启用的工程插件和外部插件里的蓝图导出。打开 **蓝图Mod导出**，新建独立声明并设好作用域、签名和权限；API 在对应的实现图里写逻辑，Hook 和 Event 则在玩法图里连上 **Hook Point**（补上原版逻辑）或 **Publish Event**，最后编译并保存资产。导出器只收录已保存资产中实际接通的 Hook 和 Event。移动或重命名资产时注意保留已发布的身份。蓝图实例 API 支持标量输入以及标量或空返回值，实际使用以生成 SDK 支持的载荷和操作组合为准。

## 构建宿主

直接用 IDE 或 UE 自带脚本编译 Editor / Game 目标即可。UBT 会把当前目标里注册的工程模块和插件模块交给框架，由框架生成绑定并在 `Intermediate/ModTools/Sources` 下准备好编译输入（包括位于各模块 `.Build.cs` 同级的 `.cpp` 文件）。

构建期间，UHT 会调用 `ModTool header generate --request GenerationRequest.json` 校验当前 C++ 和已保存蓝图的导出，并准备 C++ Hook 源码；有报错就按提示的源码位置修。发行包会自动找 ModTool 和 libclang；如果想换成自己编的本地 ModTool，设置 `UMF_MOD_TOOL_EXECUTABLE`；替换 libclang 时，用 `UMF_MHT_LIBCLANG` 和 `UMF_MHT_CLANG_RESOURCE_DIR` 分别指定库文件和资源目录。

需要单独对声明和选项做词法检查时，可以运行 `ModTool header scan --project Game.uproject --metadata-options MetadataOptions.json`。下面这条命令行（需用匹配的 Editor 执行）默认把元数据选项输出到 `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json`，供宿主构建消费产物清单：

~~~text
UnrealEditor-Cmd "<game.uproject>" -run=ModExportOptions -unattended
~~~

## 为游戏启用 Lua（可选）

要支持 Lua Mod，请从同一修订的源码中复制 [`ModExtensions_Lua`](../UnrealPlugins/ModExtensions_Lua/README.zh-CN.md) 到 `<游戏>/Plugins/ModExtensions_Lua/`，与 `ModFramework/` 并列。在游戏工程里启用该插件，重新构建宿主并生成作者 SDK。同一份 SDK 覆盖的所有目标都应启用相同的执行器。只使用内置 WASM 和蓝图执行器的游戏可跳过这一步。

插件自带 Lua。作者安装游戏 SDK，把脚本放到 `Scripts/Lua/`，通过生成的 `Resources/Authoring/<key>/Generated/Game.lua` 获取编辑器提示。给玩家分发打包好的 `.mod` 即可。

## 一键生成作者 SDK

1. 在游戏编辑器的关卡工具栏点击 **Mod Logo → 生成 Mod SDK**，等待跑完。编辑器会先保存工程，再执行一次 `ModTool sdk build-author-sdk`，直接基于当前打开工程的源码、资产和插件生成 SDK。点完成通知打开 `Saved/ModTools/DevelopmentSDK/<平台>/<插件名>`，这个目录可以直接拷贝。
2. 把这个插件目录拷到独立 Mod 工程的 `Plugins/` 下，打开 Mod 工程后点击工具栏的 **打包Mod**，成品会输出到 `Saved/PackagedMods/`。

注意把通知打开的**整个**目录完整拷走。`Manifest.json` 里记录了 Editor 身份、签名以及 `wasmSdkGenerated`、`wasmToolchainIncluded`、`blueprintBehaviorsBuilt` 等能力标记。WASI SDK 33 可由工具自动准备，也可以把 `WASI_SDK_PATH` 指向你解压好的目录。另外，SDK 生成成功只能说明导出没问题，不能替代实际打包游戏里的加载验证。

### 发布蓝图行为父类

作者插件自带带反射的 `GameExport` 模块。对应 `AScoreBoard`，作者在蓝图里会看到 **ScoreBoard Mod Behavior**，在 `ScoreBoard.h` 里会看到 `UScoreBoardModBehavior`（WASM SDK 也沿用这个类名作为自身类型的别名）；蓝图投影则保留原名，例如 `BP_ScoreBoard.h`。接收 Cooked 蓝图行为前，先确认游戏本体里已经编进了对应的宿主类——版本化发行包会单独产出宿主变体，与工具栏生成的作者 SDK 是分开的。参见[发行步骤](Reference/Tools.zh-CN.md)和[Mod 作者指南](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#创建-mod-行为蓝图)。

## 安装与准入 Mod 包

加载器默认扫描指定目录下的顶层 `.mod` 文件。只要绑定了 `StartupPackageSource()`，就会以它为准（哪怕它返回空列表），同时跳过本地启动开关和目录监听。想改成纯手动加载，需要关掉 `bLoadAtStartup` **并且**确认没有任何启动来源提供路径。

| 宿主 | 顶层 `.mod` 文件目录 |
| --- | --- |
| Windows 和 Linux | 实际游戏可执行文件旁的 `Mods/` |
| macOS 打包游戏 | `FPlatformProcess::UserSettingsDir() / <游戏工程名> / Mods` |
| iOS / iPadOS | `FPaths::ProjectSavedDir() / TEXT("Mods")` |
| Android | `FPaths::ProjectPersistentDownloadDir() / TEXT("Mods")` |
| Windows PIE | `<游戏>/Binaries/Win64/Mods/` |

要在 Windows PIE 里测 **Cooked 内容**，先打开 **Allow Cooked Content in the Editor**，启动参数加上 `-UsePaks`（Pak 模式）或 `-UsePaks -UseIoStore`（IoStore 模式）；如果要加载无版本 Cooked 资产，在 `Config/DefaultEngine.ini` 的 `[ConsoleVariables]` 下加一行 `s.AllowUnversionedContentInEditor=1`。纯程序包不涉及容器挂载。

启用发行扩展后，`ModManagement` 负责维护安装列表和当前配置方案，把选中的路径与版本交给 `ModLoader`。`ModEnv` 在 GameInstance 里锁定这份选择并启动执行器。Mod ID 是作者工程 `[Mod] Guid` 的 32 位小写十六进制表示。自定义加载流程可以在运行时通过 `FLoadPolicy::Selection` 指定要启用的 Mod、必需的 Mod 和具体版本或归档。

**默认开放社区 Mod 无需填写 `[ModLoader]` 配置。** 本地扫描会选择顶层目录下符合条件的 `.mod`。手动导入和平台下载的包由游戏或当前配置方案选中后，交给同一个加载器。下载和更新由可选的发行扩展管理。参见[玩家安装指南](GettingStarted/Player.zh-CN.md)。

每个实现都声明类 ID、直接 SDK 父类、作用域、执行器、入口和回调。宿主检查归档完整性、适用的 Cook 目标、玩法契约和授权。如果游戏缺少混合包需要的某个执行器，整套计划都可能无法启动。游戏若限制来源，应[在加载前自行处理](Security.zh-CN.md#游戏需要审批时)。

玩家从哪下载或导入 Mod、启用哪些、何时加载，全都由游戏侧掌控。下载过程可以放后台，下完之后在 Game Thread 上同步调用 `Mod::Loader::IModLoaderModule::Get().LoadPackage(Input, Policy)`，按需选下面三种输入之一：

| 输入 | 使用方式 |
| --- | --- |
| `const FString&` | 传入游戏可读的本地 `.mod` 文件路径。 |
| `TConstArrayView<uint8>` | 直接传入完整归档字节；调用返回前必须保证内存有效且不被修改。 |
| `FArchive&` | 从当前 `Tell()` 位置读到 `TotalSize()`。流需要可读可定位，调用期间由加载器独占；读完会恢复原位置，恢复失败则取消挂载。 |

三种重载共用同一套 `FLoadPolicy`。游戏与 SDK 兼容性根据已安装游戏版本或配置的范围来判；只有当包里含 Cooked 资产时，才要求宿主平台、架构、Cook 平台、UE 补丁版本和内容后端全部匹配。未加密的 Cooked 内容必须放在各自独立的包根下，包根或路径冲突都会直接拦下。

显式加载单个包时，在 Game Thread 按下面的方式传入路径和策略即可；如果有依赖关系，把整组路径一起交给 `LoadPackageSet` 并逐个检查结果。注意和启动时的策略保持一致——C++ 里默认构造出来的 `FLoadPolicy` 不会自动去读 INI：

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

启动阶段的诊断可以用 `GetStartupResults()` 查看。目录监听能感知磁盘上新放入的包，但活动会话会锁定当前包集合，覆盖替换已挂载的版本时通常需要重启进程。更多细节见[配置项](Reference/Configuration.zh-CN.md)、[来源与权限](Security.zh-CN.md)和[加载排查](Troubleshooting.zh-CN.md)。

## World

### 接入 Mod 启动与 World 就绪流程

1. 启动扫描选中的包通过准入、API 宿主就绪后，框架会自动拉起默认的 GameInstance Mod 会话。如果游戏要自行控制包集合或授权，先把 `bPrepareWorldAtStartup=False` 关掉，在准备第一个 World 前调用 `UModAPIHostSubsystem::StartExtensionSession` 传入自己的选择。持久化 Mod 实例每个会话只会收到一次加载完成回调。
2. 使用核心 World 计划时，在 Game Thread 上提前注册当前 World 的提供者、启动内容槽和必需的 Patch 锚点。可选插件的[运行时绑定](#运行时绑定)也能在 World 就绪后建立。单机默认路径下，World 子系统的 `OnWorldBeginPlay` 会在 GameMode 启动 Actor 之前自动调用 `UModExtensionSubsystem::Prepare`。如果你要自定义 World 策略，就在第一个受 Mod 影响的玩法逻辑之前手动调 `Prepare`。对于要求 Mod 计划就绪才能开局的游戏，在 `Super::StartPlay` 之前检查 `IsReady`，并通过 `SetFailureHandler` 或 `GetFailure` 上报失败。C++ Actor 里那些需要绑定自身的初始化 Hook，放到 `Super::BeginPlay()` 返回后再调。
3. 联机登录时核对游戏基础发行版、生成契约和按加载顺序排列的 Mod GUID，等客户端确认玩法计划就绪后再放行 Join。读档时先检查游戏基础发行版和必需 Mod 的 GUID，并在应用 World 效果前完成数据和引用迁移。
4. 关闭时调用 `Stop` 停掉新回调并等在途回调排空，同时清掉游戏侧持有的引用。GameInstance 上的 Mod 状态会跨地图保留，切图后要在新 World 里重新拿绑定。等所有 World 都排空后再调 `EndExtensionSession`，运行时会先释放 Mod 实例，再释放包租约。

### 提供者与权限

回调本身就能直接用绑定好的源对象。如果要公开独立的 World 提供者，用符合导出类型的存活对象调用 `UModAPIHostSubsystem::RegisterWorldProvider(TypeId, Instance)`，确认 `IsSuccess()`，保存好返回的 `FRegistration` 并维持对象生命周期。两个子系统的反射路径分别是 `/Script/ModEnv.ModAPIHostSubsystem` 和 `/Script/ModEnv.ModExtensionSubsystem`。

要开放按名查找的对象操作，在 `Prepare` 之前填好 `FWorldPolicy::NativeObjects`。每个别名绑定一个确切的导出 World `TypeId` 以及权限 ID（配合自定义授权策略使用）。填上弱引用 `Object` 后，WASM SDK 和反射行为类的类型化查找节点都能找到它；填上明确的 `FSoftClassPath` 则允许加载指定类（包括蓝图类）。`bCreate` 控制是否允许构造普通 `UObject`，`bRetain` 控制是否允许强引用租约，`bReadOnly` 控制能否通过导出 API 修改对象。每次调用都会校验注册的投影、当前 World 以及权限限制。

如果是已导出的本地玩家提供者，把它加到 `NativePlayers` 里，填好确切类型、对应本地玩家和权限 ID。SDK 里的 `FGamePlayer` 复用现有的玩家作用域和提供者注册表，玩家或控制器变动时会自动吊销旧上下文。

`FLoadPolicy::Grants` 留空时默认放行所有公开能力；一旦往里面加了条目，没列出来的 Mod ID 在加载时会被限制为空权限集，会话级覆盖则按 Mod 单独配置。接入第三方 Mod 前务必先读一遍[授权优先级](Security.zh-CN.md)。

### 运行时绑定

如果角色会在游戏中途生成或重生，可以使用可选插件 [ModExtensions_Convenience](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md)。插件运行在游戏侧，作者沿用游戏提供的 SDK 和现有打包流程。

1. 从匹配版本的仓库里把 `UnrealPlugins/ModExtensions_Convenience/` 复制到 `<游戏>/Plugins/`，与 `ModFramework/` 并排放置。在游戏工程中启用 `ModExtensions_Convenience`。
2. 只在 `.cpp` 中使用时，在游戏模块的 `.Build.cs` 中加入 `PrivateDependencyModuleNames.Add("ModConvenience");`。如果公开头文件暴露了插件类型，则使用公开依赖。
3. 包含 `ModConvenience.h` 和对应的 UE 类型头文件。在角色类中保存 `Mod::TContentSlot<USkeletalMesh> BodyMeshSlot;`。

在游戏线程中为每个角色绑定一次。框架捕获当前模型作为默认值，当前 World 就绪后应用获准的替换模型。游戏负责骨架兼容性和动画设置。

~~~cpp
// BeginPlay
BodyMeshSlot = Mod::BindContentSlot(Mod::SkeletalMesh(GetMesh()), TEXT("Body/Hero"));

// EndPlay
BodyMeshSlot.RemoveBind();
~~~

蓝图使用 **Bind Skeletal Mesh Content Slot**，将 Mesh 组件接到 **Target**，将 **Slot ID** 设为 `Body/Hero` 并保存返回的槽位。在 **End Play** 中对该槽位调用 **Remove Bind**。参阅[适配器和回调](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md#内容槽)。

向作者公布 `Body/Hero`、网格类型和骨架要求。作者需要将工程中的 `Content/UMF/Slots/Body/Hero.uasset` 打进包，并声明 `Content.Body` 权限。[作者示例](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md#mod-作者的资源约定)说明如何让打包器收集到该模型。这个动态条目无需再写进核心的 `content` 数组。若同名核心槽已有决议，优先使用核心结果。

对于运行中创建的车辆，调用 `Mod::AttachAnchor(VehicleBody, TEXT("Roof"))` 即可给车身组件开放挂载点。锚点清理、数据容器、服务与对象访问的用法见[插件指南](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md#场景和数据)。


### 内容、Patch 与服务

如果游戏需要逐项规定允许的操作、自定义候选资源校验，或要求某个 Patch 在开局前生效，可以使用以下核心接口。

1. **内容**：在 `Prepare` 前配好 `Mod::Extension::FContentSlot`（指定资产类、原版默认条目和允许的操作），用 `DefineContentSlot` 注册。像 SDK 指南里的 `Badges` 示例那样，接受 `UTexture2D` 并开启 `bAllowProvide`；就绪后在 UI 选图的地方调用 `ResolveContent(TEXT("Badges"), TEXT("HighScore"))`，先判断 `Status` 是 `Available`、`Disabled` 还是 `Missing` 再去用 `Path`，显示期间记得持有 UE 引用。想看决策过程可以查 `Candidates` 和 `bUsedFallback`。
2. **Patch**：用 `RegisterAnchor` 注册锚点，声明所属关卡、变换、权限和允许的效果，把生成 Actor、挂载组件、注册数据都关在许可范围内。读取已注册的数据用 `ResolvePatchData`，关卡卸载时记得移除锚点。Actor 和组件类效果要求在权威端执行。
3. **服务**：先公开受支持的服务类型。提供方声明服务并在 **On Mod Register** 里注册（或由 Patch Actor 承载）；消费方填好提供者的 GUID 和兼容版本，在 **On Mod Bind** 里获取服务，切图后重新获取。

下面演示游戏怎么在准备 World 之前开一个可选的纹理槽，调用完记得检查返回值处理被拒的情况：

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

每个 World 在 Game Thread 注册一次即可（必需槽不能用按需加载）。对应的[作者声明](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#声明并绑定扩展)会提供新的条目 ID，受限 Mod 需要拿到 `Content.Badges` 权限。如果要允许覆盖原版条目，打开 `bAllowReplace` 并为该 ID 配好默认项；要覆盖其他依赖 Mod 提供的条目，还需要额外开启 `bAllowReplaceProvided`，并把那个提供者列为必需依赖。

只打包你有权分发的资产。游戏自有内容通过稳定 ID、内容槽或获准别名对外开放，基础资产本身随游戏 Cook 即可——SDK 生成传的是公开契约，不会把游戏资产全量拷出去；Mod 资产来自作者工程，运行时挂在 `/Mod_<guid>/` 下。

## 存档与多人游戏

启用 `ModConvenience` 后，可以用[存档接口](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md#存档)把 UE 游戏存档与绑定字段一起保存。插件写入的槽位用插件读取。标准联机流程可以用 [`Mod::EnableNetworkHandshake(this)`](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md#联机) 在登录时检查身份，**在 PostLogin 后**比对 World 计划。如果要求在 Join 前完成全部确认，请采用下文的待处理连接流程。

游戏存档快照通过 `Mod::Extension::FModExtensionSave` 衔接。在就绪的 World 上调 `Capture`，用 `WriteNewFile` 写新文件同时保留旧槽位；读档时用 `ReadFile` 载入，调 `GetMissingMods` 找出缺的依赖，在准备下一个 World 前把包选好。接着用 `FWorldPolicy::ValidatePreparation` 校验存档准入，在 `StageSavedState` 里先把副本迁移好，再让 World 效果生效。`FModSavePolicy` 用来管理数据块版本、逐步迁移、引用校验和旧发行版例外——保留可选块，缺必需数据时直接拒绝加载。注意，WASM 自己的字段归档并不会替游戏写存档。

多人联机需要显式准备 World，并在 Game Thread 接入 `Mod::Extension::FModNetworkHandshake`：

1. 客户端登录时带上 `MakeLoginOption` 生成的参数；就绪的服务端在 Welcome 之前调用 `VerifyLogin` 和 `SendPlan`。
2. 待处理连接上调用 `ReceivePlan` 并检查错误，用 `GetExpectedPlan` 核对对端和地图，把摘要填进 `FWorldPolicy::ExpectedGameplayDigest`。
3. 客户端 World 就绪后调用 `ConfirmPlan`。服务端只有当 `ReceiveAcknowledgment` 认出确认消息且 `bAccepted` 为真时才放行 Join。流程结束或失败后都要调用 `Reset` 清理待处理状态。网络同步与断线重连仍由游戏自身负责。

## 可选的发行扩展

从同一份发行包或开发导出的 `Dist/` 目录里，把 `ModExtensions_Distribution/` 拷到 `<游戏>/Plugins/ModExtensions_Distribution/` 并在工程里启用。它和 `ModFramework` 是平级插件；如果游戏只需要本地加载 Mod，只装核心插件就行。

下面是游戏平台支持 Steam 时，`Config/DefaultGameMod.ini` 里的 Steam Workshop 示例配置：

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

构建时会自动探测可选引擎模块：缺 `SteamShared` 或 Steamworks SDK 时不会注册 Workshop；即使没有 `OnlineSubsystem`，mod.io 依然可以借助游戏传入的会话工作。Steam Workshop 支持 Win64、Linux 和 macOS 客户端，宿主负责初始化 Steam 并派发回调。除此之外还支持 `Modio`、`Nexus`、HTTP 和自定义平台——写自定义平台插件时，依赖 `ModExtensions_Distribution`、链接 `ModDistribution`，然后用 `Mod::Distribution::RegisterProviderFactory` 注册工厂即可。`LoginMode=Auto` 会复用平台会话，`Explicit` 则通过 `SetSession` 或 `SetSessionService` 接入游戏自己的登录服务。切勿把用户凭据写进 INI。

安装清单、配置方案、`UModImportTask::ImportMod(ModPath)` 以及文件选择器桥接都由 `ModManagement` 提供，支持传入本地可读路径、Android 授权内容 URI 或 Apple 选择器保留的引用。手动增删文件后它会自动刷新清单，并把当前选中的启动路径交给核心插件。编辑器内的在线发布功能则由 `ModPublishing` 负责。

## 发行

1. 冻结游戏身份与 API 契约，用匹配的宿主产物生成版本化发行包。把 `Host/Plugins/<插件>/` 装进游戏工程并启用，重新编译并验证最终 Game 可执行文件正确链接了这套运行时；作者 SDK 变体不要放进游戏工程。
2. 按选定的 Pak 或 IoStore 后端打包 Development 或 Shipping 游戏，留好原始链接回执、暂存工程以及 `Releases/<版本>/<Cook 平台>/AssetRegistry.bin`，并保证发行目录版本号与游戏项目版本一致。
3. 运行 [ModTool 发行流程](Reference/Tools.zh-CN.md)产出发行元数据和独立的作者 SDK。元数据随游戏一起分发；给作者那边提供匹配的 Editor 与目标平台说明、权限列表、安装规则以及各个示例的触发方式。

移动端只支持 ARM64 真机。在打 APK 或 IPA 之前，先对暂存游戏工程跑一遍 SDK 发行工具，把写进 `Content` 的版本文件一并打进包里：

- **Android** 使用原始 ARM64 `.so` 的链接回执，生成 `ModRuntimeRelease.json`。
- **iOS / iPadOS** 使用执行真机链接的 Mac 产出的链接回执，生成 `modruntimerelease.json`。

生成 SDK 前，游戏开发者可以在 **项目设置 → Mod Framework → 实验性** 勾选 **启用跨平台 Mod**。默认关闭，作者照常为各目标 Cook 资产。启用后，SDK 自动生成可移植包并包含迁移后的完整源资产。修改后请重新生成 SDK 并构建匹配的游戏。两种方式下，纯程序包都无需 Cook。详见[目标矩阵](Compatibility.zh-CN.md)。

## 验证完整发行

1. 把生成的 SDK 插件拷进独立 Mod 工程的 `Plugins/`，用匹配的 Editor 打开，在 `Content/` 下建一个资产或地图。
2. 验证 Event 时，在 `Content/` 下新建继承 **Mod Instance** 的具体蓝图类，在 **On Mod Register** 里用 **Register Mod Extension** 注册游戏 SDK 的事件 ID 和匹配回调。接着在工程根目录保存 `Extensions.json`，写入 `{"schemaVersion":3,"contracts":[{"id":"<published-event-id>"}]}` 并填入真实 ID，SDK 会自动读取声明并补全签名。最后在游戏里触发 Event，确认 Mod 正常收到。
3. 点工具栏上的 **打包Mod**。固定目标 SDK 会让作者选择资产平台，并把平台和架构附在文件名后。可移植包和纯程序包没有目标后缀。成品在 `Saved/PackagedMods/`，日志和结果在 `Saved/ModPackaging/<任务>/`。
4. 把打好的包放进匹配的暂存游戏里过一遍全流程：准入、资产发现与加载、材质表现、World 行为、至少一个未授权或不兼容的拒绝用例，以及退出清理。用到 WASM 回调、蓝图回调、多人联机或存档时，每一项都要单独验收，并记下本次测过的引擎版本、架构、构建配置、内容后端和渲染环境——链接、Cook 和归档检查只各自保证自己的环节。

关于作者端完整的清单与回调写法，另见随 SDK 附带的[Mod 作者指南](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)。
