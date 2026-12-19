<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Configuration.zh-CN.md)

# Configuration and Mod metadata

[Documentation](../README.md) · [Game integration](../GameDeveloperGuide.md) · [Files and commands](Tools.md) · [Sources and grants](../Security.md)

## Which file?

| Owner and file | Entries |
| --- | --- |
| Game — `Config/DefaultGameMod.ini` | `[ModSDK]`, `[ModExportMetadata]`, `[ModLoader]`, and distribution settings. Editable via **Project Settings → Plugins → Mod Framework** or **Mod Distribution**. |
| Game — `Config/DefaultGame.ini` | `ProjectID` and `ProjectVersion` under `[/Script/EngineSettings.GeneralProjectSettings]`, plus `bUseIoStore` under `[/Script/UnrealEd.ProjectPackagingSettings]`. |
| Game — `Config/DefaultEngine.ini` | Set `s.AllowUnversionedContentInEditor=1` under `[ConsoleVariables]` to load unversioned cooked assets in Windows Editor. |
| Author — `Config/DefaultGame.ini` | `[Mod] Guid`, a persistent nonzero GUID generated on first package if missing. Keep exactly one. |
| Author — `Extensions.json` | Optional extension manifest at the project root. The toolbar picks it up automatically; headless commandlet runs specify `extensionsFile` in the request. |

UE's settings UI reads the `GameMod` config hierarchy, whereas the standalone SDK reader opens the project's `DefaultGameMod.ini` directly. Use `+Key=value` for array items and `Key=value` for scalars. Below is a minimal example that adds a permission **choice** while leaving automatic standalone preparation on:

~~~ini
[ModSDK]
SDKVersion=1.0.0

[ModExportMetadata]
+APIPermissions=ScoreWrite

[ModLoader]
bPrepareWorldAtStartup=True
~~~

## ModSDK

Whenever you change these keys, rebuild the host and regenerate the SDK together. Leave unused keys out completely.

| Key | Type and default | Effect |
| --- | --- | --- |
| `PluginName` | Identifier, inferred | Versioned bundles default to `GameModSDK_<projectId>` when the project has a valid GUID; otherwise the first Runtime module name or project name plus `ModSDK`. |
| `SDKVersion` | Three numeric parts, `0.0.0` if omitted | Leaving it out selects development mode. When set, it is compiled into ModLoader; a blank string can fail validation. |
| `NativeNamespace` | Identifier, inferred | Generated C++ namespace. Keep it aligned with the host artifacts. |
| `bEnableCrossPlatformMod` | Boolean, off by default | The game developer selects **Project Settings → Plugins → Mod Framework → 实验性 → 启用跨平台Mod**. The generated SDK fixes the packaging mode. Author projects and build requests cannot override it. |

The Editor accepts up to 80 ASCII letters, digits and underscores, starting with a letter. The name `ModDevelopmentSDKEditor` is reserved. The [standalone reader](../../UnrealPlugins/ModFramework/Tools/Source/Common/Files/GameModConfig.cpp) accepts the keys in the table. Leave `ModCookTargets` unset. Portable packages include the migrated source assets, so check redistribution rights before enabling this option.

## ModExportMetadata

Every key here is a string array. The [options reader](../../UnrealPlugins/ModFramework/Source/Runtime/ExportMetadata/Private/ModExportMetadataOptions.cpp) fills in defaults only when a key is omitted; clearing a list explicitly keeps it empty. Values are trimmed, and blank, duplicate, or comma-containing entries are ignored.

| Key | Default | Purpose |
| --- | --- | --- |
| `APIScopes` | `World`, `Player` | Provider scopes available to API declarations. |
| `APIThreads` | `GameThread` | Allowed call threads (adding another label does not enable worker-thread calls). |
| `APIPermissions` | Empty | Permission names available in `Permissions`; the game still issues actual grants separately. |
| `EventSourceScopes` | `World` | Event source scope. |
| `EventPublishRules` | `Immediate`, `NextTick` | Synchronous or queued event dispatch. |

## ModLoader

All supported Mod types load without archive approval by default. Version and digest pins are optional and apply only to the specified Mod ID. See [Migration](../Migration.md) for changes to the old settings.

These defaults apply to the built-in startup scan. A bound package source provides its own paths and can customize policy, while explicit `LoadPackage` calls use whichever `FLoadPolicy` you pass in. In the table below, `<id>` is the Mod GUID as 32 lowercase hex digits and `<sha>` is a 64-digit SHA-256 hex digest.

| Key | Type and default | Effect |
| --- | --- | --- |
| `bLoadAtStartup` | bool, true | Scan local files when no startup source is bound. |
| `bWatchForChanges` | bool, true | Watch the local directory alongside discovery (on mobile, the directory must already exist). Session updates may wait for a new session. |
| `bPrepareWorldAtStartup` | bool, true | Start the default GameInstance session once startup loads finish and prepare standalone Worlds during `OnWorldBeginPlay`. |
| `bEnableAllMods` | bool, true | Select all eligible packages when `EnabledMods` is empty. Setting this false with an empty list selects nothing. |
| `EnabledMods` | ID array, empty | Explicit Mod selection, overriding `bEnableAllMods`. |
| `RequiredMods` | ID array, empty | Missing entries block World preparation; make sure they are also selected. |
| `PinnedArchives` | String array, empty | `<id>=<sha>` pins a Mod ID to exact archive bytes. |
| `PinnedVersions` | String array, empty | `<id>=<version>` pins a Mod ID to a version. Both pin lists share one map and version pins are applied last, so only use one pin per ID. |
| `PreparationTimeoutSeconds` | float, 120 | Finite archive and cache time budget, 1–3600 seconds. |
| `NetworkBaseCompatibilitySha256` | Digest, unset | Approved common base digest. When omitted, multiplayer falls back to `baseRegistrySha256` from release metadata; if neither yields a valid digest, base gameplay identity is unavailable. |
| `GameplayReleases` | String array, empty | `<sha>=<releaseId>=<compatibility digest>` maps an archive to a gameplay release. Unmapped archives default both fields to `<ModId>-<version>`. |

## Distribution extension

These keys belong to `ModExtensions_Distribution` (see the `Workshop` example in [Optional distribution extension](../GameDeveloperGuide.md#optional-distribution-extension)). Keep credentials in the session service rather than INI files.

| Section | Keys | Type, default, and meaning |
| --- | --- | --- |
| `ModDistribution` | `EnabledProviders`, `DefaultProvider` | String array (empty by default); `DefaultProvider` falls back to the first enabled instance. |
| `ModDistribution` | `bEnablePlatformDownloads`, `bEnableLocalModPlacement`, `bEnableModImport` | Booleans. Platform downloads default off, local placement defaults on, and import mirrors local placement by default. |
| `ModDistribution` | `bEnableCrossProviderSearch`, `bEnableSubscriptions`, `bEnableSubscriptionSync` | Booleans, all default true. Search and subscription behavior also depends on what each provider supports. |
| `ModDistribution.Provider.<instance>` | `Type`, `LoginMode`, `BaseUrl`, `GameId` | `Type` defaults to `<instance>`. `LoginMode` defaults to `Auto` (`Explicit` and `Anonymous` are also supported). `BaseUrl` and `GameId` are provider-specific strings, empty by default. |
| `ModManagement` | `bAutoInstallAfterDownload`, `bAutoDownloadDependencies`, `bEnableUpdateCheck`, `bEnableAutoUpdate` | Booleans. Auto-install, dependency download, and update checks default on; auto-update defaults off. |
| `ModManagement` | `bEnableVersionManagement`, `bEnableProfiles`, `bEnableModPacks`, `bEnableMultiplayerSync` | Booleans, all default true—toggle version management, profiles, mod packs, and multiplayer sync. |

## Mod metadata

The [UMFMOD header and `UMF.ModPackage` manifest](../../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModPackageFormat.h) both use version **1**. Keep `guid` stable across releases. Bump the three-part `version` when publishing changes. The author project name supplies `name`.

| Location | What it describes |
| --- | --- |
| Manifest | `game` identifies the game and SDK. `packageRoot` is `/Mod_<guid>/`. Each record in `implementations` identifies the class, SDK parent, scope, executor, entry point and callbacks. |
| Payload index | `manifestSha256` covers the manifest. `programs` lists files by `executorId`, relative `path`, `size` and `sha256`. This array is empty for a content-only package. |
| Cooked content | Only packages containing UE assets declare a single `target` in the manifest and include container `entries` in the index. |
| Packaging result | Use `artifact` to locate the archive and `sha256` for an optional exact file pin. The manifest's `sourceSha256` identifies the source inputs. |

For `Extensions.json` schema 3 (dependencies, conflicting GUIDs, grants, contracts, services, content slots, and Patches), see the [author guide's declaration table](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#declare-and-bind-extensions). The [commandlet packaging request](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#headless-packaging) uses its own schema 0.
