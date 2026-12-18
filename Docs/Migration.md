<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Migration.zh-CN.md)

# Migrating an integration or Mod

[Documentation](README.md) · [Compatibility](Compatibility.md) · [Configuration](Reference/Configuration.md) · [Troubleshooting](Troubleshooting.md)

Apply only the steps that match your old layout. Start from the documentation at the installed Git tag. Keep an intact copy of the working game, SDK, Mod sources, GUIDs and saves. The historical names below identify migration cases. They do not establish a release chronology.

## Game projects

| Earlier integration | Current action |
| --- | --- |
| `ModRuntime` plugin | Replace descriptor references with `ModFramework`. Keep old copies outside plugin search paths. Install one matching tool distribution. |
| Individual `ModDistributionSteam`, `ModDistributionModio` or `ModDistributionNexus` plugins | Enable sibling `ModExtensions_Distribution` if needed. Retain the appropriate module dependencies. If removing the extension, review local placement and startup discovery first. |
| Mod sections in `DefaultGame.ini` | Move `[ModLoader]`, `[ModExportMetadata]`, `[ModDistribution]`, provider sections and `[ModManagement]` to `Config/DefaultGameMod.ini`. Preserve array operators. Keep UE project identity and packaging in `DefaultGame.ini`. |
| `Config/ModSDK.json` or legacy cook lists | Use only `PluginName`, `SDKVersion` and `NativeNamespace` under `[ModSDK]`. Omit `ModCookTargets`. Select each target in the author packaging workflow. |
| Older host subsystem module paths | Use `ModEnv` for `UModAPIHostSubsystem` and `UModExtensionSubsystem`. Update serialized references to `/Script/ModEnv.ModAPIHostSubsystem` and `/Script/ModEnv.ModExtensionSubsystem` where applicable. |
| Separate legacy tool launchers | Use the [ModTool groups](Reference/Tools.md). Regenerate target inputs and SDK artifacts together. Old intermediate directory names may remain. |

For renamed API and Hook methods, use `CompatibleNames` only for equivalent signatures and semantics. Introduce a new contract identity or a compatible adapter for a breaking change. Rebuild the Editor and Game, publish an SDK and communicate changed grants and release ranges.

## Native libraries to WASM

The [executor transition](https://github.com/Nelaric/UnrealModFramework/commit/d0854a8760de38c5ebe595d2c3ef23b5c8a27f87) replaced the native Mod loading workflow. The current [source collector](../UnrealPlugins/ModFramework/Tools/Source/SDK/Templates/DevelopmentEditor/Private/Packaging/ModNativeSources.cpp) rejects the old entry and ABI include. Native image inspection code and shared host ABI definitions can still exist in the repository.

1. Return to source. Remove `UMF_OpenGameInstanceV0`, hand-managed host/session tables and direct inclusion of `ModExtensionABI.h` from the Mod. DLL, SO and Dylib payloads cannot be converted by renaming or repacking.
2. Move persistent state to a direct `UModInstance` subclass. Derive World implementations directly from the published SDK parents. Replace manual callbacks with the generated overrides. Extract shared logic into helpers. Replace `ReflectNativeMod` workflows with SDK reflection for Mod-owned objects and exported calls for game access.
3. Replace OS access, UE pointers and exception-based control flow. The current generated class body uses `ThisClass` and `Super` in place of `UMFThis` and `UMFSuper`. Regenerate headers and rebuild with the SDK's packaged compiler. [WASM examples](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#wasm)

## Blueprint and content upgrades

Reparent each extension to an approved SDK class. Replace source getters and static calls with behavior member nodes. Recompile graphs and recook content. Keep `[Mod] Guid` in the **author** project's `DefaultGame.ini`. Replace name-based dependencies with GUIDs and use author `/Game/` soft paths in content declarations. Rebuild every target with the updated SDK.

Have the game team review new archive hashes, update pins and test the gameplay trigger in a fresh process. Keep the prior release until saves and multiplayer identities have a migration path. [Security](Security.md) · [Game integration](GameDeveloperGuide.md)
