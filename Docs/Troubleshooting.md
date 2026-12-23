<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Troubleshooting.zh-CN.md)

# Troubleshooting

[Documentation](README.md) · [FAQ](FAQ.md) · [Game integration](GameDeveloperGuide.md) · [Mod author guide](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md)

Always start with the first step that failed—packaging, archive loading, World preparation, and gameplay execution each emit their own diagnostics.

[Logs](#logs) · [Editor and SDK](#editor-and-sdk) · [Packaging](#packaging) · [Loading](#loading) · [Gameplay](#gameplay) · [Multiplayer](#multiplayer)

## Logs

| Step | Where to look |
| --- | --- |
| Generate SDK | Click **打开构建日志** or open the game Editor's Output Log and filter on `LogModFrameworkEditor`. After a successful run, check `Intermediate/ModTools/DevelopmentSDK/AuthorResult.json` and the output `Manifest.json`. |
| Package Mod | Under `<author project>/Saved/ModPackaging/<task>/`, compare `Request.json` with `Result.json`, and search `Editor.log` for the first compiler, Cook, or `LogModPackaging` error. The Editor logs jobs under `LogModPackageEditor`. |
| Load archive | Filter the game log or PIE Output Log on `LogModLoader`—warnings often include a numeric error code and detail string. You can also inspect `GetStartupResults()` or the returned `FLoadResult`. |
| Start gameplay | Check `LogModAPIHost`, `LogModExtensionWorld`, `LogModExtensionHost`, and `UModExtensionSubsystem::GetFailure()`. Whether logs exist and where they live depends on the game (especially in Shipping builds). |

## Editor and SDK

| Symptom | Check and resolve |
| --- | --- |
| Game plugin won't load | Verify `Plugins/ModFramework/ModFramework.uplugin`, make sure only one copy is visible to UE, and confirm the matching ModTool, libclang, and target Wasmtime library are present. Build the C++ Editor target. A single-platform archive may omit dependencies for other targets. |
| Missing toolbar | Check you're in the right project's Level Editor: the game needs `ModFrameworkEditor` for **生成 Mod SDK**, while authors need `DevelopmentEditor` for **打包Mod**. Enable the plugin and restart. |
| SDK generation fails | Save all assets and fix the first UBT or UHT error. Check module registration, Editor target, write permissions, and the three valid `[ModSDK]` keys (drop legacy cook lists). If WASI SDK 33 provisioning fails, point `WASI_SDK_PATH` to a local install. |
| Author project fails to open or package | Use the exact matching Editor build and companion plugins in a standalone project. The project name must match the `.uproject` stem, start with an ASCII letter, stay within 64 ASCII letters/digits/underscores, and avoid colliding with plugin names. |
| Missing Blueprint parent or node | Search **All Classes** for the exported **Mod Behavior** label, and check `Source/GameExport/Public/` for a Blueprintable parent. Call inherited nodes on **Self**, check for a Blueprint projection, and recompile after updating the SDK. |
| API missing from SDK | Confirm the exporting module is registered and check `ModExportMacros.h`, signatures, and options. For Blueprints, wire up the Hook/Event nodes, compile, and save. Rebuild, regenerate, and compare against the installed SDK. |

[Installation](GameDeveloperGuide.md#install-modframework) · [Tool paths](Reference/Tools.md) · [Configuration](Reference/Configuration.md)

## Packaging

- **No content or implementations found** — Save your assets or include a published SDK header under `Source/<module>/`. Extension classes must be concrete and inherit directly from an SDK parent; UE-only includes can cause a file to be skipped.
- **WASM compile or link error** — Check that `Native/Include/SDK/Public/ModWasmTypes.json` matches `Resources/Toolchains/Wasm/`, and keep `.generated.h` as the last include. Look out for nullary overrides, forbidden OS imports, C++ exceptions, and native UE dependencies. See [Migration](Migration.md).
- **Lua file ignored or no SDK overrides found** — Use an SDK with `Resources/Authoring/<key>/Generated/Game.lua`. Save UTF-8 source in `Scripts/Lua/` with a lowercase `.lua` extension. Declare at least one SDK method such as `function ModInstance:OnModLoadCompleted()` or a service provider. Check for a local variable shadowing the SDK table name.
- **Unexpected target picker or Cook failure** — Even a single saved template map turns the project into a content package. Verify the [compatibility matrix](Compatibility.md), local UE platform support, and platform SDK; fix broken references; use a writable workspace and a clean output path outside `Content/` and SDK resources.
- **Manifest rejected** — Use schema version 3, published IDs, unique GUIDs, and matching signatures. Only reference saved `/Game/` assets included in this migration, and make sure manual subscriptions have matching `contracts`.

## Loading

**No discovery** — Check the [game's Mods directory](GameDeveloperGuide.md#install-and-admit-packages), verify `.mod` files sit at the top level, and check the active profile and `bLoadAtStartup`. Remember that a bound startup source overrides local scanning even when empty. Restart the process when testing replacement builds.

Cross-reference [ELoadError in ModLoader.h](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModLoader.h) with `FLoadResult::Detail`:

| Result | Action |
| --- | --- |
| `Untrusted` | Read `FLoadResult::Detail` for the missing capability. Compare required grants and service permissions with the entry for this Mod ID in `FLoadPolicy::Grants`. See [Permissions](Security.md). |
| `BackendUnavailable` | Verify Pak support. In Windows Editor, turn on **Allow Cooked Content in the Editor**, avoid `-NoPak`, and pass `-UsePaks` (Pak) or `-UsePaks -UseIoStore` (IoStore). Make sure PIE is still running—a loose-file backend alone cannot mount IoStore. |
| `Incompatible` | Compare the game ID, base release, SDK and signatures. Confirm that the game includes every required executor. Cooked packages also require matching UE patch version, cook platform, architecture and backend. |
| `InvalidPolicy` | Check the preparation timeout and the GUIDs, versions and digests in the runtime selection policy. |
| `NotSelected` | Check `bEnableAllMods` for the built-in scan or review the active profile and runtime package selection. |
| `InputUnavailable`, `InvalidArchive`, `IntegrityFailure` | Check file readability, download completeness, archive format, and digest, then re-download from a trusted source. |
| `LimitExceeded`, `TimedOut`, `CacheFailure` | Check the reported limit, preparation time, disk space, and cache permissions; shrink package size or count if needed. |
| `Conflict`, `PlanRejected` | Fix duplicate package roots, conflicting revisions, missing dependencies, out-of-range versions, incompatible pairs, or dependency cycles, and submit the set together. |
| `InvalidContainer`, `MountFailed` | Recook with the asset registry included, and verify namespace, unencrypted containers, and package visibility. For stream inputs, check seeking and position restore. |
| `WrongThread`, `Busy`, `RestartRequired` | Call on the Game Thread when no other load is running, wait for the pinned session to end when requested, or restart the game if required. |

## Gameplay

**A dynamic slot still shows the original mesh.** For [`Body/Hero`](../UnrealPlugins/ModExtensions_Convenience/README.md#author-asset-convention), confirm the packaged asset is `UMF/Slots/Body/Hero.Hero` relative to the Mod root and `requiredGrants` includes `Content.Body`. If `GetCandidates()` is empty, look for a missing runtime reference from a packaged Blueprint or asset. If candidates exist, check for a core decision, a tie at the lowest `LoadRank` or the wrong asset class. A one-shot query before readiness returns the original. A bound member can update later, but the game must still apply it to the visible component.

- **Missing asset** — Check `packageRoot` against the Mod GUID, then inspect `ResolveContent`'s status, candidates, action permissions, fallback, and asset class. Make sure the game actually consumes the winning entry.
- **Mounted but inactive** — Check session selection and `Prepare`. If status is `NotReady`, read the World failure detail, and confirm that the game includes the required executors and any matching `GameExport` host classes.
- **Missing Hook or Event** — Make sure gameplay triggers the marked method or wired node *after* World readiness. Check source type, authority, stage, override name, and signature. Keep queued Event sources alive through the tick, invoke continuations exactly once in wrappers, and never replay an already-committed operation.
- **Failed call** — For `BindingExpired` or `ObjectUnavailable`, reacquire a fresh binding. For `ReadOnly`, `ScopeMismatch`, or `PermissionDenied`, check the receiver and grant policy. `QueueFull` means the event was dropped—throttle publication rate.

## Multiplayer

For the optional [network helpers](../UnrealPlugins/ModExtensions_Convenience/README.md#networking), distinguish an identity rejection at login from a disconnect after `PostLogin`. For the latter, compare the loaded maps and the dynamic asset paths, required grants and profile order on both peers. The following steps apply to the core handshake.

Compare the handshake protocol, base game version, base registry digest, generated contracts and ordered Mod GUIDs across both peers. If `MakeLoginOption` returns empty, check for a valid `baseRegistrySha256` in the game release metadata. Walk through login verification, pending connection, map, client `ExpectedGameplayDigest`, readiness and pre-Join acknowledgment in order. Reset stale handshake state before retrying. See [Integration order](GameDeveloperGuide.md#persistence-and-multiplayer).

When [filing an issue](https://github.com/Nelaric/UnrealModFramework/issues/new/choose), attach the first error with surrounding log lines, repro steps, framework revision, game and SDK versions, UE build, platform, configuration, content backend, and Mod ID—with credentials and personal info removed.
