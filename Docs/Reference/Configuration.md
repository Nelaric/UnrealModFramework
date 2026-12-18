<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Configuration.zh-CN.md)

# Configuration and Mod metadata

[Documentation](../README.md) · [Game integration](../GameDeveloperGuide.md) · [Files and commands](Tools.md) · [Trust rules](../Security.md)

## Which file?

| Owner and file | Entries |
| --- | --- |
| Game — `Config/DefaultGameMod.ini` | `[ModSDK]`, `[ModExportMetadata]`, `[ModLoader]` and distribution settings. Use **Project Settings → Plugins → Mod Framework** or **Mod Distribution**. |
| Game — `Config/DefaultGame.ini` | `[/Script/EngineSettings.GeneralProjectSettings]` for `ProjectID` and `ProjectVersion`. `[/Script/UnrealEd.ProjectPackagingSettings]` for `bUseIoStore`. |
| Game — `Config/DefaultEngine.ini` | `[ConsoleVariables]` can enable `s.AllowUnversionedContentInEditor=1` for unversioned cooked assets in Windows Editor. |
| Author — `Config/DefaultGame.ini` | `[Mod] Guid` is a persistent nonzero GUID. Packaging creates it when absent. Keep exactly one. |
| Author — `Extensions.json` | Optional declarations at the project root. The toolbar detects this file. Set `extensionsFile` in a commandlet request. |

The UE settings readers use the `GameMod` hierarchy. The standalone SDK reader reads the project's `DefaultGameMod.ini` directly. Use `+Key=value` for an array entry and `Key=value` for a scalar. For example, the following game offers a permission **choice** and keeps automatic standalone preparation.

~~~ini
[ModSDK]
SDKVersion=1.0.0

[ModExportMetadata]
+APIPermissions=ScoreWrite

[ModLoader]
bPrepareWorldAtStartup=True
~~~

## ModSDK

Rebuild the host and regenerate the SDK together after changes. Omit unused keys entirely.

| Key | Type and default | Effect |
| --- | --- | --- |
| `PluginName` | Identifier, inferred | Versioned bundles prefer `GameModSDK_<projectId>` for a valid project GUID. Otherwise the first Runtime module name or project name gets the `ModSDK` suffix. |
| `SDKVersion` | Three numeric components, `0.0.0` when absent | Omission selects development mode. The game compiles the version into ModLoader. A blank value can fail validation. |
| `NativeNamespace` | Identifier, inferred | Generated C++ namespace. Keep it consistent with the host artifacts. |

The editor accepts ASCII letters, digits and underscores, starting with a letter, up to 80 characters. `ModDevelopmentSDKEditor` is reserved as a plugin name. The [standalone reader](../../UnrealPlugins/ModFramework/Tools/Source/Common/Files/GameModConfig.cpp) accepts **only these three keys**. The settings UI also exposes `ModCookTargets`. Leave that array unset. An entry in this section can stop SDK generation. Choose the cook target when packaging.

## ModExportMetadata

All fields are string arrays. The [options reader](../../UnrealPlugins/ModFramework/Source/Runtime/ExportMetadata/Private/ModExportMetadataOptions.cpp) supplies defaults only for absent choices. Explicitly clearing a list keeps it empty. Each value is trimmed. Empty, duplicate and comma-containing entries are ignored.

| Key | Default | Purpose |
| --- | --- | --- |
| `APIScopes` | `World`, `Player` | Provider scopes available to API declarations. |
| `APIThreads` | `GameThread` | Supported invocation thread. Adding a label cannot create worker-thread support. |
| `APIPermissions` | Empty | Names accepted in `Permissions`. The game separately grants them. |
| `EventSourceScopes` | `World` | Event source scope. |
| `EventPublishRules` | `Immediate`, `NextTick` | Synchronous or queued event delivery. |

## ModLoader

These defaults apply to the built-in startup flow. A bound package source supplies its own paths and can change the policy. Explicit `LoadPackage` calls use their supplied `FLoadPolicy`. Array examples use `<id>` for the Mod GUID in 32 lowercase hexadecimal digits and `<sha>` for a 64-digit SHA-256 hex digest.

| Key | Type and default | Effect |
| --- | --- | --- |
| `bLoadAtStartup` | bool, true | Scan local files when no source is bound. |
| `bWatchForChanges` | bool, true | Start a local watch with discovery. On mobile the directory must exist. Session changes can be deferred. |
| `bPrepareWorldAtStartup` | bool, true | Start the default GameInstance session on startup completion and prepare standalone Worlds at `OnWorldBeginPlay`. |
| `bEnableAllMods` | bool, true | Select eligible packages when `EnabledMods` is empty. False with an empty list selects none. |
| `EnabledMods` | ID array, empty | Explicit selection overrides the all-Mod default. |
| `RequiredMods` | ID array, empty | Missing entries block preparation. Include them in your selection. |
| `PinnedArchives` | String array, empty | `<id>=<sha>` selects exact bytes. |
| `PinnedVersions` | String array, empty | `<id>=<version>` selects a version. Both pin arrays share a map. Version pins are processed last. Choose one pin per ID. |
| `TrustedPackageSha256` | String array, empty | One approved archive digest per entry. Use the result's `sha256` after review. |
| `bEnforcePackageAllowlist` | Optional bool, automatic | Omitted means enforce for all if the list has entries. True with no entries rejects all. False retains the separate cooked-content check. |
| `PreparationTimeoutSeconds` | float, 120 | Archive and cache budget, finite, 1–3600 seconds. |
| `NetworkBaseCompatibilitySha256` | Digest, unset | Approved common digest. When omitted, multiplayer uses `baseRegistrySha256` from release metadata. If neither supplies a valid digest, the base gameplay identity is unavailable. |
| `GameplayReleases` | String array, empty | `<sha>=<releaseId>=<compatibility digest>` maps an archive to a gameplay release. Without a mapping both fields default to `<ModId>-<version>`. |

## Distribution extension

These settings apply to `ModExtensions_Distribution`. The [provider example](../GameDeveloperGuide.md#optional-distribution-extension) uses the instance name `Workshop`. Keep credentials in the session service.

| Section | Keys | Type, default and meaning |
| --- | --- | --- |
| `ModDistribution` | `EnabledProviders`, `DefaultProvider` | Name array, empty. Default name falls back to the first enabled instance. |
| `ModDistribution` | `bEnablePlatformDownloads`, `bEnableLocalModPlacement`, `bEnableModImport` | bool. Downloads default off, local placement on. Import defaults to the local placement value. |
| `ModDistribution` | `bEnableCrossProviderSearch`, `bEnableSubscriptions`, `bEnableSubscriptionSync` | bool, true. Search and subscription features depend on provider capabilities. |
| `ModDistribution.Provider.<instance>` | `Type`, `LoginMode`, `BaseUrl`, `GameId` | Type defaults to the instance name. Login defaults to `Auto`, with `Explicit` and `Anonymous` policies. URL and game ID are provider-specific strings, empty by default. |
| `ModManagement` | `bAutoInstallAfterDownload`, `bAutoDownloadDependencies`, `bEnableUpdateCheck`, `bEnableAutoUpdate` | bool. Installation, dependencies and checks default on. Automatic update defaults off. |
| `ModManagement` | `bEnableVersionManagement`, `bEnableProfiles`, `bEnableModPacks`, `bEnableMultiplayerSync` | bool, true. Enable version management, profiles, packs and multiplayer synchronization. |

## Mod metadata

Packaging writes `UMF.ModPackage` schema 7. Keep its `guid` stable, change the three-component `version` for new revisions and use the author project name as `name`. The SDK derives `game`, `packageRoot` and `implementations`. A WASM payload adds `wasmProgram`. Cooked content adds `target`. The source digest `sourceSha256` and the archive digest `sha256` identify different inputs. Use the latter for approval.

Use [the author guide's declaration table](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#declare-and-bind-extensions) for `Extensions.json` schema 3, dependencies, conflicting GUIDs, grants, contracts, services, content and Patches. The [commandlet request](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#headless-packaging) has its own schema 0.
