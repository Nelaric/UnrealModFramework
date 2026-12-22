<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# Mod 发行扩展

`ModExtensions_Distribution` 让游戏接入本地导入、在线搜索与下载、版本管理和配置方案，也为编辑器提供发布接口。游戏负责玩家界面和登录流程，扩展把选中的 Mod 版本和路径交给 `ModFramework` 加载。

## 接入游戏

1. 从同一份发行包或开发导出目录中取出两个插件，分别放到 `<游戏>/Plugins/ModFramework/` 和 `<游戏>/Plugins/ModExtensions_Distribution/`。
2. 在游戏工程中启用这两个插件，重新构建 Editor 和游戏目标。直接使用 C++ 接口时，在调用方的 `.Build.cs` 中按需添加模块依赖。安装和配置方案用 `ModManagement`，平台请求和账号会话用 `ModDistribution`。
3. 打开 **项目设置 → Mod Framework**。在 **4. 分发平台** 中配置平台实例，在 **5. 获取与安装** 中控制平台下载。设置保存在 `Config/DefaultGameMod.ini`，也可以直接编辑该文件。

默认允许手动放置本地 Mod，文件导入跟随这项设置。平台下载默认关闭。只需在游戏中导入和管理本地文件时，可以跳过平台配置。

## 导入并启用本地 Mod

1. 将文件选择器返回的可读 `.mod` 路径传给蓝图异步节点 **Import Mod**。在 C++ 中用 `UModImportTask::ImportMod(ModPath)` 创建任务，绑定事件后调用 `Activate()`。任务结束前保持源文件可读。
2. 在 `OnSucceeded` 中取得安装记录，在 `OnFailed` 中向玩家显示 `Error`。通过 GameInstance 的 `UModManagementSubsystem` 调用 `GetInstalledMods()` 列出所有已安装版本，包括已禁用的包。
3. 调用 `SetModEnabled(Guid, true)` 启用选中的 Mod，检查返回结果。`GetSelectedMods()` 给出当前配置方案解析出的加载顺序，`GetModState(Guid)` 可查看实际运行状态。如果 `IsRestartRequired()` 返回真，提示玩家重新开始会话或重启游戏。

玩家可以用 `CreateProfile` 和 `SwitchProfile` 为不同存档保留不同的 Mod 组合，用 `PinVersion` 固定版本。联机前，游戏可以通过 `UModMultiplayerSubsystem` 对照服务器清单检查并补齐所需的 Mod。

## 接入在线目录

以自托管目录为例。将下面的配置加入 `Config/DefaultGameMod.ini`，把 `BaseUrl` 替换为存放 `Catalog.json` 的目录地址。示例中的 `Community` 是游戏自定义的平台实例名，`HttpCatalog` 是适配器类型。省略 `DefaultProvider` 时，默认使用第一个启用的实例。

```ini
[ModDistribution]
bEnablePlatformDownloads=True
+EnabledProviders=Community

[ModDistribution.Provider.Community]
Type=HttpCatalog
LoginMode=Anonymous
BaseUrl=https://mods.example.com/releases/
```

在该目录中放入 `Catalog.json` 和对应的 `.mod` 文件。将示例中的 GUID、版本和文件名换成实际包的信息。`downloadUrl` 的相对路径以 `BaseUrl` 为起点。

```json
[
  {
    "guid": "00b18c3d74a54d69acf94051744df378",
    "name": "ScoreEcho",
    "version": "1.0.0",
    "downloadUrl": "ScoreEcho-1.0.0.mod"
  }
]
```

在游戏界面中使用 GameInstance 的 `UModAcquisitionSubsystem` 完成搜索和下载。

1. 绑定 `OnSearchFinished` 和 `OnDownloadFinished`，调用 `SearchMods(Player, Query)`。按请求 ID 匹配回调。跨平台搜索时，部分平台失败仍可能返回结果。
2. 玩家选中条目后，把它的 `Listing` 传给 `DownloadFrom(Player, Listing)`。默认会下载缺少的依赖并在下载后安装。若在 `[ModManagement]` 中设置了 `bAutoInstallAfterDownload=False`，下载成功后用 `InstallCachedMod(Player, DownloadId)` 安装缓存的包。
3. 通过 `UModUpdatesSubsystem` 查询更新和管理订阅。默认开启更新检查，自动更新默认关闭。订阅等操作取决于平台支持。

## 选择其他分发平台

| `Type` | 接入要点 |
| --- | --- |
| `Http` | 可直接下载指定 URL 的包。配置 `BaseUrl` 后也可查询目录。两种 HTTP 适配器都需要配置 `UploadUrl` 才能发布。 |
| `Steam` | Steam 创意工坊支持 Win64、Linux 和 macOS 客户端。构建时需要 `SteamShared` 和 Steamworks SDK，游戏负责初始化 Steam 并派发回调。 |
| `Modio` | 填写 mod.io 的数字 `GameId`。`ApiKey` 会随游戏分发，只能用于可公开的应用密钥。 |
| `Nexus` | 将 `GameDomain` 设为 Nexus Mods 上该游戏的网址短名。 |
| `Blueprint` | 实现 `UModDistributionProvider`，把蓝图生成类的路径填入 `ProviderClass`。 |

`LoginMode=Anonymous` 不发送凭据。`Auto` 优先使用游戏提供的会话，也允许适配器复用平台会话。`Explicit` 要求游戏通过 `SetSession` 或 `SetSessionService` 提供会话。用户令牌请交给会话服务管理，切勿写入 INI。自定义 C++ 适配器可通过 `Mod::Distribution::RegisterProviderFactory` 注册。

## 从编辑器发布

- **发布 Mod** 时，在 `FModPublishDraft` 中列出 GUID 和版本相同的 `.mod` 文件，以及要发布到的实例。保存草稿只写入本地文件。确认后调用 `UModPublishingLibrary::PublishMod` 提交，部分失败时可用 `RetryFailed` 只重试失败项。
- **分发作者 SDK** 时，使用 `UModSdkDistributionLibrary::DistributeGameSDK` 将 SDK 发布到受信任的本地或挂载目录。作者工程可以从该目录安装或更新 SDK，并用 `Config/ModSDK.lock.json` 锁定版本。

这两个接口由编辑器模块 `ModPublishing` 提供。`ModDistributionEditor` 在 **Mod Framework** 栏目下注册五个发行扩展设置页。

[插件总览](../README.zh-CN.md) · [Steam 创意工坊配置示例](../../Docs/GameDeveloperGuide.zh-CN.md#可选的发行扩展) · [完整配置参考](../../Docs/Reference/Configuration.zh-CN.md#发行扩展)
