<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Configuration.md) | 简体中文

# 配置与 Mod 元数据

[文档首页](../README.zh-CN.md) · [游戏接入](../GameDeveloperGuide.zh-CN.md) · [文件与命令](Tools.zh-CN.md) · [信任规则](../Security.zh-CN.md)

## 应该改哪个文件

| 归属与文件 | 内容 |
| --- | --- |
| 游戏端 `Config/DefaultGameMod.ini` | `[ModSDK]`、`[ModExportMetadata]`、`[ModLoader]` 以及发行设置；可在**项目设置 → 插件 → Mod Framework** 或 **Mod Distribution** 里改。 |
| 游戏端 `Config/DefaultGame.ini` | `[/Script/EngineSettings.GeneralProjectSettings]` 里的 `ProjectID` 和 `ProjectVersion`，以及 `[/Script/UnrealEd.ProjectPackagingSettings]` 里的 `bUseIoStore`。 |
| 游戏端 `Config/DefaultEngine.ini` | 在 Windows Editor 里加载无版本 Cooked 资产时，在 `[ConsoleVariables]` 下加 `s.AllowUnversionedContentInEditor=1`。 |
| 作者端 `Config/DefaultGame.ini` | `[Mod] Guid`，持久的非零 GUID（缺少时首次打包会自动生成，保持唯一即可）。 |
| 作者工程根目录 `Extensions.json` | 可选扩展声明。工具栏会自动扫描它；命令行打包时在请求里传 `extensionsFile`。 |

UE 设置界面走 `GameMod` 配置层级，独立 SDK 工具则直接读工程里的 `DefaultGameMod.ini`。数组项写 `+Key=value`，标量写 `Key=value`。下面是一个最简示例，注册一个**可选权限名**并保持单机自动准备：

~~~ini
[ModSDK]
SDKVersion=1.0.0

[ModExportMetadata]
+APIPermissions=ScoreWrite

[ModLoader]
bPrepareWorldAtStartup=True
~~~

## ModSDK

改完这里的配置要同步重编宿主并重新生成 SDK，用不到的键直接不写。

| 键 | 类型与默认值 | 作用 |
| --- | --- | --- |
| `PluginName` | 标识符，自动推导 | 版本化包在项目 GUID 有效时优先用 `GameModSDK_<projectId>`，否则取首个 Runtime 模块名或工程名拼上 `ModSDK`。 |
| `SDKVersion` | 三段数字，省略为 `0.0.0` | 省略代表开发模式。设置后会编进游戏的 ModLoader，留空字符串可能导致校验失败。 |
| `NativeNamespace` | 标识符，自动推导 | 生成的 C++ 命名空间，须和宿主产物保持一致。 |

编辑器允许以字母开头、最多 80 个字符的 ASCII 字母/数字/下划线，`ModDevelopmentSDKEditor` 是保留插件名。[独立读取器](../../UnrealPlugins/ModFramework/Tools/Source/Common/Files/GameModConfig.cpp)只认**上面这三个键**。虽然设置面板里也能看到 `ModCookTargets`，但请留空不要配——写进 `[ModSDK]` 可能会直接拦停 SDK 生成，Cook 目标改在打包 Mod 时选择。

## ModExportMetadata

这里全是字符串数组。[选项读取器](../../UnrealPlugins/ModFramework/Source/Runtime/ExportMetadata/Private/ModExportMetadataOptions.cpp)只在未配置时补默认值，手动清空后会保持为空。每个条目会自动去掉首尾空白，空值、重复项和带逗号的值都会被忽略。

| 键 | 默认值 | 用途 |
| --- | --- | --- |
| `APIScopes` | `World`、`Player` | API 声明可选的提供者作用域。 |
| `APIThreads` | `GameThread` | 允许的调用线程（加别的名称并不会开启工作线程支持）。 |
| `APIPermissions` | 空 | `Permissions` 里可用的权限名，实际授权仍由游戏另行发放。 |
| `EventSourceScopes` | `World` | Event 来源作用域。 |
| `EventPublishRules` | `Immediate`、`NextTick` | 同步分发或排队投递事件。 |

## ModLoader

下列默认值适用于内置启动流程。绑定了启动包来源后，路径和策略由来源决定；手动调 `LoadPackage` 则按传入的 `FLoadPolicy` 走。表里的 `<id>` 是 32 位小写十六进制 Mod GUID，`<sha>` 是 64 位十六进制 SHA-256 摘要。

| 键 | 类型与默认值 | 行为 |
| --- | --- | --- |
| `bLoadAtStartup` | bool，true | 未绑定启动来源时扫描本地目录。 |
| `bWatchForChanges` | bool，true | 随本地发现一起开目录监听（移动端要求目录已存在）；会话变动可能延后到下次会话生效。 |
| `bPrepareWorldAtStartup` | bool，true | 启动加载完后开启默认 GameInstance 会话，并在 `OnWorldBeginPlay` 自动准备单机 World。 |
| `bEnableAllMods` | bool，true | `EnabledMods` 为空时选中所有合格包；设为 false 且列表为空时不选任何包。 |
| `EnabledMods` | ID 数组，空 | 显式选择要启用的 Mod，会覆盖默认全选。 |
| `RequiredMods` | ID 数组，空 | 缺其中任何一项都会阻止准备，记得把它们加进选择范围。 |
| `PinnedArchives` | 字符串数组，空 | `<id>=<sha>`，把指定 Mod 锁死到确切归档字节。 |
| `PinnedVersions` | 字符串数组，空 | `<id>=<版本>`，按版本锁定。两种固定规则共用同一张表且版本后生效，每个 ID 只选其一。 |
| `TrustedPackageSha256` | 字符串数组，空 | 每项一个通过审批的整包摘要，审查后填入打包结果的 `sha256`。 |
| `bEnforcePackageAllowlist` | 可选 bool，自动 | 省略时只要名单非空就对所有包生效；设为 true 且名单为空会拒掉所有包；设为 false 时仍保留独立的 Cooked 内容检查。 |
| `PreparationTimeoutSeconds` | float，120 | 归档和缓存准备的时间上限，1–3600 秒内的有限值。 |
| `NetworkBaseCompatibilitySha256` | 摘要，未设置 | 获准的共同基础摘要。省略时联机退回用发行元数据里的 `baseRegistrySha256`；两边都拿不到有效摘要就无法建立基础玩法身份。 |
| `GameplayReleases` | 字符串数组，空 | `<sha>=<发行 ID>=<兼容摘要>`，把归档映射到玩法发行版；未映射时两个字段默认都是 `<ModId>-<版本>`。 |

## 发行扩展

以下配置属于 `ModExtensions_Distribution`（配置示例见[可选的发行扩展](../GameDeveloperGuide.zh-CN.md#可选的发行扩展)里的 `Workshop`）。用户凭据请交给会话服务保管，不要写进配置。

| 配置节 | 键 | 类型、默认值与含义 |
| --- | --- | --- |
| `ModDistribution` | `EnabledProviders`、`DefaultProvider` | 名称数组默认为空；`DefaultProvider` 不填时默认取第一个启用的实例。 |
| `ModDistribution` | `bEnablePlatformDownloads`、`bEnableLocalModPlacement`、`bEnableModImport` | bool。平台下载默认关，本地放置默认开，导入默认跟随本地放置。 |
| `ModDistribution` | `bEnableCrossProviderSearch`、`bEnableSubscriptions`、`bEnableSubscriptionSync` | bool，默认全开；实际搜索和订阅能力取决于各平台支持。 |
| `ModDistribution.Provider.<实例名>` | `Type`、`LoginMode`、`BaseUrl`、`GameId` | `Type` 默认取实例名；`LoginMode` 默认 `Auto`，也支持 `Explicit` 和 `Anonymous`；`BaseUrl` 和 `GameId` 是平台专属字符串，默认为空。 |
| `ModManagement` | `bAutoInstallAfterDownload`、`bAutoDownloadDependencies`、`bEnableUpdateCheck`、`bEnableAutoUpdate` | bool。下载后自动安装、自动下依赖和更新检查默认开，自动更新默认关。 |
| `ModManagement` | `bEnableVersionManagement`、`bEnableProfiles`、`bEnableModPacks`、`bEnableMultiplayerSync` | bool，默认全开，分别控制版本管理、配置方案、整合包和多人同步。 |

## Mod 元数据

打包写出的是 `UMF.ModPackage` 版本 7：`guid` 跨版本保持不变，发新版时更新三段式 `version`，`name` 取作者工程名；`game`、`packageRoot` 和 `implementations` 由 SDK 推导。含 WASM 载荷时会多出 `wasmProgram`，含 Cooked 内容时会多出 `target`。注意 `sourceSha256` 是源输入摘要、`sha256` 才是归档摘要，审批时用的是后者。

关于 `Extensions.json` 版本 3（依赖、冲突 GUID、授权、契约、服务、内容槽与 Patch），见[作者指南的声明表](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#声明并绑定扩展)。[无界面打包请求](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#无界面打包)单独采用版本 0。
