<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Troubleshooting.zh-CN.md)

# Troubleshooting

[Documentation](README.md) · [FAQ](FAQ.md) · [Game integration](GameDeveloperGuide.md) · [Mod author guide](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md)

Start at the first failed step. Packaging, loading, preparing a World and reaching the gameplay operation each have separate diagnostics.

[Logs](#logs) · [Editor and SDK](#editor-and-sdk) · [Packaging](#packaging) · [Loading](#loading) · [Gameplay](#gameplay) · [Multiplayer](#multiplayer)

## Logs

| Step | Evidence |
| --- | --- |
| Generate SDK | Use **打开构建日志** or the game's Editor Output Log. Filter on `LogModFrameworkEditor`. After success read `Intermediate/ModTools/DevelopmentSDK/AuthorResult.json` and the output `Manifest.json`. |
| Package Mod | In the author project's `Saved/ModPackaging/<task>/`, compare `Request.json` with `Result.json`. Look in `Editor.log` for the first compiler, Cook or `LogModPackaging` error. The Editor reports jobs via `LogModPackageEditor`. |
| Load archive | Filter the game log or PIE Output Log on `LogModLoader`. Warnings can include a numeric code and detail. Inspect `GetStartupResults()` or the returned `FLoadResult`. |
| Start gameplay | Check `LogModAPIHost`, `LogModExtensionWorld`, `LogModExtensionHost` and `UModExtensionSubsystem::GetFailure()`. Available logs and their locations depend on the game, especially in Shipping. |

## Editor and SDK

| Symptom | Check and resolve |
| --- | --- |
| Game plugin cannot start | Check `Plugins/ModFramework/ModFramework.uplugin`, one visible installation, matching tool, libclang and target Wasmtime library. Build the C++ Editor target. A single-platform archive can lack other targets' dependencies. |
| Missing toolbar | Use the correct Level Editor. The game uses `ModFrameworkEditor` for **生成 Mod SDK**. Authors need `DevelopmentEditor` for **打包Mod**. Enable the owning plugin and restart. |
| SDK generation fails | Save assets and check the first UBT or UHT error. Verify module registration, Editor target, write access and the three supported `[ModSDK]` keys. Omit legacy cook lists. Supply WASI SDK 33 via `WASI_SDK_PATH` if provisioning fails. |
| Author project fails to open or package | Match the exact Editor build and companion plugins. Use a standalone project. Match the `.uproject` stem, start with an ASCII letter, use at most 64 ASCII letters, digits or underscores and avoid plugin names. |
| Missing Blueprint parent or node | In **All Classes** search the exported **Mod Behavior** label. Check `Source/GameExport/Public/` for a Blueprintable parent. Use inherited nodes on **Self**. Check for a Blueprint projection. Recompile after SDK changes. |
| API missing from SDK | Register the exporting game module, check `ModExportMacros.h`, signature and choices. Connect graph Hook/Event nodes, compile and save. Rebuild, regenerate and compare with the installed SDK. |

[Installation](GameDeveloperGuide.md#install-modframework) · [Tool paths](Reference/Tools.md) · [Configuration](Reference/Configuration.md)

## Packaging

- **No content or implementations found** — Save assets or include a published SDK header under `Source/<module>/`. Make extensions concrete and derive directly from an SDK parent. UE-only includes can exclude a file.
- **WASM compile or link error** — Match `Native/Include/SDK/Public/ModWasmTypes.json` and `Resources/Toolchains/Wasm/`. Include the matching `.generated.h` last. Check nullary overrides, forbidden OS imports, exceptions and native UE dependencies. [Port native code](Migration.md)
- **Unexpected target picker or Cook failure** — Even a saved template map makes a content package. Check the [target matrix](Compatibility.md), local UE support and platform SDK. Resolve missing references. Use a writable workspace and a fresh output outside `Content/` and SDK resources.
- **Manifest rejected** — Use schema 3, published IDs, distinct GUIDs and matching signatures. Reference saved `/Game/` objects included in this migration. Manual subscriptions need matching `contracts`.

## Loading

**No discovery** — Check the [game directory](GameDeveloperGuide.md#install-and-admit-packages), top-level `.mod` files, active profile and `bLoadAtStartup`. A bound startup source overrides local scanning even when empty. Use a fresh process for replacements.

Check [ELoadError in ModLoader.h](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModLoader.h) together with `Detail`.

| Result | Action |
| --- | --- |
| `Untrusted` | Check the archive `sha256`, general allowlist, exact digest pin and required grants. Pinning a version or disabling the general list cannot approve cooked content. [Approval matrix](Security.md) |
| `BackendUnavailable` | Confirm Pak support. In Windows Editor allow cooked content, avoid `-NoPak` and use `-UsePaks` for Pak or `-UsePaks -UseIoStore` for IoStore. Check PIE is still active. A loose-file backend alone cannot mount IoStore. |
| `Incompatible` | Compare project ID, base release, SDK, signatures and WASM protocol. For content compare UE patch, cook platform, architecture and backend. Rebuild with the matching SDK. |
| `InvalidPolicy`, `NotSelected` | Check timeout, digest syntax, selection, required IDs and pins. A version pin can supersede a digest pin on the same ID. |
| `InputUnavailable`, `InvalidArchive`, `IntegrityFailure` | Check readability, transfer completion, format and digest. Obtain the original file again through a trusted channel. |
| `LimitExceeded`, `TimedOut`, `CacheFailure` | Check the reported bound, preparation time, storage and cache permissions. Reduce package size or count if necessary. |
| `Conflict`, `PlanRejected` | Resolve duplicate roots, conflicting revisions, missing dependencies, version ranges, incompatible pairs and cycles. Submit the set together. |
| `InvalidContainer`, `MountFailed` | Recook with the asset registry. Check namespace, unencrypted containers and package visibility. For streams check seeking and position restoration. |
| `WrongThread`, `Busy`, `RestartRequired` | Run on the Game Thread outside another load. Wait for the pinned session to end when indicated. Restart the game if required. |

## Gameplay

- **Missing asset** — Compare `packageRoot` with the GUID. Check `ResolveContent` status, candidates, action permissions, fallback and asset class. The game must consume the winning entry.
- **Mounted but inactive** — Check session selection and `Prepare`. For `NotReady` read the World failure. Check for the WASM backend or matching `GameExport` host classes as appropriate.
- **Missing Hook or Event** — Trigger the marked method or connected node after readiness. Check source type, authority, stage, override name and signature. Keep queued Event sources alive through the tick. Continue exactly once in a wrapper. Never replay a committed operation.
- **Failed call** — For `BindingExpired` or `ObjectUnavailable` reacquire a valid binding. For `ReadOnly`, `ScopeMismatch` or `PermissionDenied` check the receiver and policy. `QueueFull` means the event was not queued. Reduce publication rate.

## Multiplayer

Compare the base registry digest or approved common digest, contracts and gameplay releases on both peers. An empty `MakeLoginOption` result can indicate missing release identity. Check login verification, pending connection, map, client `ExpectedGameplayDigest`, readiness and acknowledgment before Join. Reset stale handshake state before retrying. [Integration order](GameDeveloperGuide.md#persistence-and-multiplayer)

When [reporting an issue](https://github.com/Nelaric/UnrealModFramework/issues/new/choose), include the first error with context, reproduction, framework revision, game and SDK versions, UE build, platform, configuration, backend and Mod ID. Redact credentials and personal information.
