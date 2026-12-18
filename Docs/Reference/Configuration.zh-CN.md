<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Configuration.md) | 简体中文

# 配置与 Mod 元数据

[文档首页](../README.zh-CN.md) · [游戏接入](../GameDeveloperGuide.zh-CN.md) · [文件与命令](Tools.zh-CN.md) · [信任规则](../Security.zh-CN.md)

## 应该改哪个文件

| 归属与文件 | 内容 |
| --- | --- |
| 游戏端 `Config/DefaultGameMod.ini` | `[ModSDK]`、`[ModExportMetadata]`、`[ModLoader]` 及发行设置。可通过**项目设置 → 插件 → Mod Framework** 或 **Mod Distribution** 编辑。 |
| 游戏端 `Config/DefaultGame.ini` | `[/Script/EngineSettings.GeneralProjectSettings]` 下的 `ProjectID` 和 `ProjectVersion`，以及 `[/Script/UnrealEd.ProjectPackagingSettings]` 下的 `bUseIoStore`。 |
| 游戏端 `Config/DefaultEngine.ini` | 在 Windows Editor 加载无版本 Cooked 资产时，可在 `[ConsoleVariables]` 下设置 `s.AllowUnversionedContentInEditor=1`。 |
| 作者端 `Config/DefaultGame.ini` | `[Mod] Guid` 是持久的非零 GUID，缺少时由打包器创建。只能有一个。 |
| 作者工程根目录 `Extensions.json` | 可选扩展声明。工具栏自动识别该文件，使用命令行时在请求中指定 `extensionsFile`。 |

UE 设置读取器使用 `GameMod` 配置层级，独立 SDK 读取器直接读取工程的 `DefaultGameMod.ini`。数组项用 `+Key=value`，标量用 `Key=value`。下例在游戏中增加一个**可选权限名**，保留单机自动准备。

~~~ini
[ModSDK]
SDKVersion=1.0.0

[ModExportMetadata]
+APIPermissions=ScoreWrite

[ModLoader]
bPrepareWorldAtStartup=True
~~~

## ModSDK

改动后同步重建宿主和 SDK，不使用的键直接省略。

| 键 | 类型与默认值 | 作用 |
| --- | --- | --- |
| `PluginName` | 标识符，自动推导 | 版本化包在项目 GUID 有效时优先用 `GameModSDK_<projectId>`。其他情形使用首个 Runtime 模块名或工程名加 `ModSDK`。 |
| `SDKVersion` | 三段数字，省略为 `0.0.0` | 省略时选择开发模式。版本编入游戏的 ModLoader，显式空值可能无法通过校验。 |
| `NativeNamespace` | 标识符，自动推导 | 生成的 C++ 命名空间，须与宿主产物一致。 |

编辑器接受以字母开头的 ASCII 字母、数字和下划线，最多 80 个字符。插件名保留 `ModDevelopmentSDKEditor`。[独立读取器](../../UnrealPlugins/ModFramework/Tools/Source/Common/Files/GameModConfig.cpp)仅接受**上述三个键**。设置界面还显示 `ModCookTargets`，请保持该数组未设置。将其写入该节可能中止 SDK 生成。请在打包时选择 Cook 目标。

## ModExportMetadata

所有字段均为字符串数组。[选项读取器](../../UnrealPlugins/ModFramework/Source/Runtime/ExportMetadata/Private/ModExportMetadataOptions.cpp)仅在未配置时提供默认值，显式清空后仍为空。各项去除首尾空白，忽略空值、重复项和含逗号的项。

| 键 | 默认值 | 用途 |
| --- | --- | --- |
| `APIScopes` | `World`、`Player` | API 声明可选的提供者作用域。 |
| `APIThreads` | `GameThread` | 支持的调用线程。添加名称无法开启工作线程调用。 |
| `APIPermissions` | 空 | `Permissions` 可用名称，游戏另行授权。 |
| `EventSourceScopes` | `World` | Event 来源作用域。 |
| `EventPublishRules` | `Immediate`、`NextTick` | 同步或排队投递事件。 |

## ModLoader

下列默认值适用于内置启动流程。已绑定的包来源提供自己的路径并可调整策略。显式 `LoadPackage` 调用使用传入的 `FLoadPolicy`。数组示例中的 `<id>` 指 32 位小写十六进制 Mod GUID，`<sha>` 指 64 位十六进制 SHA-256 摘要。

| 键 | 类型与默认值 | 行为 |
| --- | --- | --- |
| `bLoadAtStartup` | bool，true | 未绑定来源时扫描本地文件。 |
| `bWatchForChanges` | bool，true | 随本地发现启动监听。移动端要求目录已存在，会话变更可能延迟生效。 |
| `bPrepareWorldAtStartup` | bool，true | 启动加载完成后开启默认 GameInstance 会话，单机 World 在 `OnWorldBeginPlay` 准备。 |
| `bEnableAllMods` | bool，true | `EnabledMods` 为空时选择全部合格包。设为 false 且列表为空时不选任何包。 |
| `EnabledMods` | ID 数组，空 | 显式选择优先于默认全选。 |
| `RequiredMods` | ID 数组，空 | 缺失时阻止准备，应将其纳入选择。 |
| `PinnedArchives` | 字符串数组，空 | `<id>=<sha>` 选择确切归档。 |
| `PinnedVersions` | 字符串数组，空 | `<id>=<版本>` 选择版本。两种固定规则共用映射，版本后处理。每个 ID 只选一种。 |
| `TrustedPackageSha256` | 字符串数组，空 | 每项一个获准归档摘要。审查后使用打包结果的 `sha256`。 |
| `bEnforcePackageAllowlist` | 可选 bool，自动 | 省略时名单非空即对全部包强制执行。true 加空名单会拒绝所有包。false 仍保留独立的 Cooked 内容检查。 |
| `PreparationTimeoutSeconds` | float，120 | 归档和缓存准备预算，1–3600 秒内的有限值。 |
| `NetworkBaseCompatibilitySha256` | 摘要，未设置 | 获准的共同摘要。省略时联机使用发行元数据中的 `baseRegistrySha256`。两者都无法提供有效摘要时，无法取得基础玩法身份。 |
| `GameplayReleases` | 字符串数组，空 | `<sha>=<发行 ID>=<兼容摘要>` 将归档映射到玩法发行版。无映射时两个字段默认均为 `<ModId>-<版本>`。 |

## 发行扩展

以下配置用于 `ModExtensions_Distribution`。[平台示例](../GameDeveloperGuide.zh-CN.md#可选的发行扩展)使用实例名 `Workshop`。凭据由会话服务保管。

| 配置节 | 键 | 类型、默认值与含义 |
| --- | --- | --- |
| `ModDistribution` | `EnabledProviders`、`DefaultProvider` | 名称数组默认为空。未设置默认名称时取首个启用实例。 |
| `ModDistribution` | `bEnablePlatformDownloads`、`bEnableLocalModPlacement`、`bEnableModImport` | bool。默认关闭平台下载、开启本地放置，导入默认跟随本地放置。 |
| `ModDistribution` | `bEnableCrossProviderSearch`、`bEnableSubscriptions`、`bEnableSubscriptionSync` | bool，true。搜索和订阅还取决于平台能力。 |
| `ModDistribution.Provider.<实例名>` | `Type`、`LoginMode`、`BaseUrl`、`GameId` | 类型默认取实例名。登录默认 `Auto`，还可使用 `Explicit` 和 `Anonymous`。地址与游戏 ID 为平台专属字符串，默认为空。 |
| `ModManagement` | `bAutoInstallAfterDownload`、`bAutoDownloadDependencies`、`bEnableUpdateCheck`、`bEnableAutoUpdate` | bool。默认开启下载后安装、依赖下载和更新检查，关闭自动更新。 |
| `ModManagement` | `bEnableVersionManagement`、`bEnableProfiles`、`bEnableModPacks`、`bEnableMultiplayerSync` | bool，true。开启版本管理、配置方案、整合包和多人同步。 |

## Mod 元数据

打包生成 `UMF.ModPackage` 版本 7。保持 `guid` 稳定，新修订更新三段式 `version`，`name` 来自作者工程名。SDK 推导 `game`、`packageRoot` 和 `implementations`。WASM 载荷附带 `wasmProgram`，Cooked 内容附带 `target`。`sourceSha256` 标识源输入，`sha256` 标识归档，审批使用后者。

有关 `Extensions.json` 版本 3、依赖、冲突 GUID、授权、契约、服务、内容和 Patch，参阅[作者指南声明表](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#声明并绑定扩展)。[命令行打包请求](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#无界面打包)单独使用版本 0。
