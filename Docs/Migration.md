<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Migration.zh-CN.md)

# Migrating an integration or Mod

[Documentation](README.md) · [Compatibility](Compatibility.md) · [Configuration](Reference/Configuration.md) · [Troubleshooting](Troubleshooting.md)

Only apply the items that match your older setup. Start from the docs at your installed Git tag, and keep an untouched backup of your working game, SDK, Mod sources, GUIDs, and saves. The historical names below are just here to help identify migration cases—they don't imply a release timeline.

## Game projects

**Project settings control general loader behavior.** The loader ignores `EnabledMods`, `RequiredMods`, `PinnedArchives` and `PinnedVersions` under `[ModLoader]`. If any of these keys restricted loading, move those selections to player profiles or the runtime `FLoadPolicy::Selection` before upgrading. The built-in scan selects all eligible packages by default.

**Multiplayer and saves identify Mods by GUID.** Remove the old `GameplayReleases` and `NetworkBaseCompatibilitySha256` settings. Upgrade clients and servers together to handshake protocol 1. Both sides need the same valid `baseRegistrySha256` in the game release metadata. Different versions of the same Mod can pass the handshake, so enforce any exact version requirements through runtime package selection. Existing save metadata remains readable and block migrations still apply.

Remove any references to `FLoadPolicy::GameplayReleases`, `FMountedPackage::GameplayRelease`, `FWorldPolicy::GameplayReleaseId` and `FModSavePolicy::AcceptOlderMod` and rebuild affected host modules. This change alone requires no author SDK regeneration or Mod repackaging.

**Archive approval has moved to game code.** The loader ignores the former `[ModLoader]` keys `TrustedPackageSha256` and `bEnforcePackageAllowlist`. Even games that left both unset now accept selected cooked packages without a digest pin. If you rely on approval, [implement it for every load path](Security.md#when-a-game-requires-approval) before deploying this update.

Remove those keys and any references to the two deleted `FLoadPolicy` members, then rebuild modules that use the structure. This change alone requires no Mod repackaging.

| Earlier integration | Current action |
| --- | --- |
| `ModRuntime` plugin | Update descriptor references to `ModFramework`, move old copies out of UE's plugin search paths, and install one matching tool distribution. |
| Separate `ModDistributionSteam`, `ModDistributionModio`, or `ModDistributionNexus` plugins | Enable the sibling `ModExtensions_Distribution` plugin if you still need it and keep the matching module dependencies. If you're dropping it, check your local placement and startup discovery rules first. |
| Mod sections in `DefaultGame.ini` | Move `[ModLoader]`, `[ModExportMetadata]`, `[ModDistribution]`, provider sections, and `[ModManagement]` into `Config/DefaultGameMod.ini` (keeping array operators intact). Leave UE project identity and packaging in `DefaultGame.ini`. |
| `Config/ModSDK.json` or legacy cook lists | Keep only `PluginName`, `SDKVersion`, and `NativeNamespace` under `[ModSDK]`, and drop `ModCookTargets`—authors now pick targets during packaging. |
| Older host subsystem module paths | Depend on `ModEnv` for `UModAPIHostSubsystem` and `UModExtensionSubsystem`, and update any serialized paths to `/Script/ModEnv.ModAPIHostSubsystem` and `/Script/ModEnv.ModExtensionSubsystem`. |
| Separate legacy tool launchers | Switch to the unified [ModTool command groups](Reference/Tools.md) and regenerate target inputs and SDK artifacts together (some old intermediate folder names may remain). |

When renaming API or Hook methods, use `CompatibleNames` only if the signature and semantics stay identical. For breaking changes, introduce a new contract ID or a compatible adapter, rebuild both Editor and Game, ship a fresh SDK, and let authors know about updated grants or release ranges.

## Native libraries to WASM

The [executor transition](https://github.com/Nelaric/UnrealModFramework/commit/d0854a8760de38c5ebe595d2c3ef23b5c8a27f87) replaced the old native-library Mod workflow, and the current [source collector](../UnrealPlugins/ModFramework/Tools/Source/SDK/Templates/DevelopmentEditor/Private/Packaging/ModNativeSources.cpp) rejects the legacy entry point and ABI header include (though some native image inspection code and shared host ABI definitions still live in the repo).

1. Start from source. Remove `UMF_OpenGameInstanceV0`, hand-maintained host/session tables, and direct `#include "ModExtensionABI.h"` directives—existing DLL, SO, or Dylib binaries can't be migrated by renaming or repacking.
2. Move persistent state into a direct `UModInstance` subclass, inherit World implementations directly from published SDK parents, replace manual callbacks with generated overrides, and pull shared code into helper classes. Swap old `ReflectNativeMod` setups for SDK reflection on Mod-owned objects and exported calls for game access.
3. Strip out OS calls, raw UE pointers, and C++ exception control flow. Generated class bodies now use `ThisClass` and `Super` instead of `UMFThis` and `UMFSuper`. Regenerate headers and rebuild using the SDK's bundled compiler. See [WASM examples](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#wasm).

## Blueprint and content upgrades

Reparent each extension directly to an approved SDK class, swap old source getters and static calls for behavior member nodes, recompile graphs, and recook assets. Keep `[Mod] Guid` untouched in the **author** project's `DefaultGame.ini`, switch name-based dependencies to GUIDs, and use author `/Game/` soft paths in content declarations. Rebuild every target platform with the updated SDK.

If you pinned a release, update the pin when switching builds. Test gameplay triggers in a fresh process. Keep the prior release around until saves and multiplayer identities have a clean migration path. See [Security](Security.md) and [Game integration](GameDeveloperGuide.md).
