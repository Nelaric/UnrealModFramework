<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# Mod distribution

`ModExtensions_Distribution` lets players import local files, search online catalogs, download Mods and manage versions and profiles. It also provides publishing APIs in the Editor. The game supplies the player interface and sign-in flow. The extension passes the selected versions and file paths to `ModFramework` for loading.

## Set up the game

1. Copy both plugins from the same release or development export into `<game>/Plugins/ModFramework/` and `<game>/Plugins/ModExtensions_Distribution/`.
2. Enable both plugins in the game project and rebuild the Editor and game targets. For C++ access, add the modules you use to the calling module's `.Build.cs`. Use `ModManagement` for installations and profiles and `ModDistribution` for provider requests and account sessions.
3. Open **Project Settings → Mod Framework**. Configure providers under **4. 分发平台** and enable downloads under **5. 获取与安装**. These pages save changes to `Config/DefaultGameMod.ini`. You can also edit this file directly.

Manual placement of local Mods is enabled by default. File imports follow the same setting unless overridden. Platform downloads are off by default. You can skip provider setup if the game only needs local imports and installation management.

## Import and enable a local Mod

1. Pass a readable `.mod` path from the file picker to the **Import Mod** async Blueprint node. In C++, create the task with `UModImportTask::ImportMod(ModPath)`, bind its events, then call `Activate()`. Keep the file readable until the task finishes.
2. Read the installation record from `OnSucceeded` or show the player the `Error` from `OnFailed`. Call `GetInstalledMods()` on the GameInstance's `UModManagementSubsystem` to list every installed version, including disabled packages.
3. Call `SetModEnabled(Guid, true)` and check the result. `GetSelectedMods()` returns the load order resolved for the active profile. Use `GetModState(Guid)` to see what is actually running. If `IsRestartRequired()` returns true, prompt the player to start a new session or restart the game.

Use `CreateProfile` and `SwitchProfile` to let players keep separate Mod sets for different saves. Use `PinVersion` to keep a specific release. Before joining a multiplayer game, `UModMultiplayerSubsystem` can compare installed Mods with the server manifest and fetch missing requirements.

## Connect an online catalog

For a self-hosted catalog, add the following settings to `Config/DefaultGameMod.ini`. Replace `BaseUrl` with the directory that serves `Catalog.json`. Here `Community` is the instance name you choose and `HttpCatalog` is the adapter type. If you omit `DefaultProvider`, the first enabled instance becomes the default.

```ini
[ModDistribution]
bEnablePlatformDownloads=True
+EnabledProviders=Community

[ModDistribution.Provider.Community]
Type=HttpCatalog
LoginMode=Anonymous
BaseUrl=https://mods.example.com/releases/
```

Place `Catalog.json` and the corresponding `.mod` file in that directory. Replace the example GUID, version and filename with those of your package. Relative `downloadUrl` paths resolve against `BaseUrl`.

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

Connect the game's search and download controls to the GameInstance's `UModAcquisitionSubsystem`.

1. Bind `OnSearchFinished` and `OnDownloadFinished`, then call `SearchMods(Player, Query)`. Match each callback to its request ID. A search across providers can return results even if some providers fail.
2. Pass the selected entry's `Listing` to `DownloadFrom(Player, Listing)`. By default, the subsystem fetches missing dependencies and installs the downloaded packages. If you set `bAutoInstallAfterDownload=False` under `[ModManagement]`, call `InstallCachedMod(Player, DownloadId)` after the download succeeds to install the cached package.
3. Use `UModUpdatesSubsystem` to check for updates and manage subscriptions. Update checks are on by default and automatic updates are off. Support for subscriptions varies by provider.

## Choose another provider

| `Type` | Integration notes |
| --- | --- |
| `Http` | Downloads from a supplied URL and can query a catalog when you set `BaseUrl`. Both HTTP adapters require `UploadUrl` for publishing. |
| `Steam` | Steam Workshop supports Win64, Linux and macOS clients. Builds require `SteamShared` and the Steamworks SDK. The game initializes Steam and dispatches callbacks. |
| `Modio` | Set the numeric mod.io `GameId`. Use only a public application key for `ApiKey` because it ships with the game. |
| `Nexus` | Set `GameDomain` to the game's URL slug on Nexus Mods. |
| `Blueprint` | Implement `UModDistributionProvider` and set `ProviderClass` to the generated Blueprint class path. |

`LoginMode=Anonymous` sends no credentials. `Auto` prefers a game-supplied session and allows the adapter to reuse a platform session. `Explicit` requires the game to provide a session through `SetSession` or `SetSessionService`. Keep user tokens in the session service and out of INI files. Register custom C++ adapters with `Mod::Distribution::RegisterProviderFactory`.

## Publish from the Editor

- **Mod releases** — List the `.mod` files for one GUID and version and the destination instances in an `FModPublishDraft`. Saving a draft only writes a local file. Call `UModPublishingLibrary::PublishMod` to submit it. If some uploads fail, use `RetryFailed` to retry just those files.
- **Author SDKs** — Use `UModSdkDistributionLibrary::DistributeGameSDK` to publish an SDK to a trusted local or mounted directory. Author projects can install or update the SDK from that directory and pin versions in `Config/ModSDK.lock.json`.

The `ModPublishing` Editor module provides both APIs. `ModDistributionEditor` registers the five distribution pages under **Mod Framework**.

[Plugin overview](../README.md) · [Steam Workshop configuration](../../Docs/GameDeveloperGuide.md#optional-distribution-extension) · [Configuration reference](../../Docs/Reference/Configuration.md#distribution-extension)
