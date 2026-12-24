<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# UnrealModFramework API

The [published API reference](https://docs.nelaric.com/UnrealModFramework/API/) is generated from framework headers on `main`. Check the game publisher's SDK for the actual classes, permissions, and callbacks exposed by a given game release. Links out of the generated site open repository pages on `main`; switch to the matching Git tag for older versions.

[Documentation](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/README.md) · [Integration](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/GameDeveloperGuide.md) · [Author SDK](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) · [Configuration](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Reference/Configuration.md) · [Tools](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Reference/Tools.md) · [Troubleshooting](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Troubleshooting.md)

## Game integration

Search the API site by class or header name. Unless an interface says otherwise, call runtime APIs on the Game Thread.

| Task | Public entry point | Contract |
| --- | --- | --- |
| Export a capability | `ExportMetadata`, `ModExportMacros.h` | Annotate C++ methods with `MOD_EXPORT_API`, `MOD_EXPORT_HOOK`, or `MOD_EXPORT_EVENT`. For Blueprints, use the **蓝图Mod导出** panel. |
| Inspect a download | `Mod::Loader::InspectArchive` in `ModArchiveInspection.h` | Reads a stable file on disk once runtime config is initialized (safe on worker threads). Checks metadata and hashes without admitting or mounting. |
| Admit packages | `Mod::Loader::IModLoaderModule::Get()` in `ModLoader.h` | `LoadPackage` accepts a path, byte span, or seekable archive; use `LoadPackageSet` or `LoadDirectory` for groups, and check `FLoadResult::Error` and `Detail`. |
| Provide game access | `UModAPIHostSubsystem` in `ModEnv` | Register live providers, hold their registrations, and open callers in the right World or local player context. `ModAPI` enforces scope and permissions. |
| Prepare the core World plan | `UModExtensionSubsystem` in `ModEnv` | Define core content slots and required Patch anchors before `Prepare`. Check its return value and `IsReady`. Use `GetFailure` or `SetFailureHandler` for failures and `Stop` before ending the session. |
| Bind assets and components during play | [`ModConvenience.h` in the optional runtime plugin](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModExtensions_Convenience/README.md) | Use `Mod::BindContentSlot` or the corresponding Blueprint node to follow an asset field or component property. Call `RemoveBind()` on the handle to stop. `Mod::SpawnAnchor` and `Mod::AttachAnchor` accept live scene components. |
| Access services, objects and persistent data | [`ModConvenience` guide](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModExtensions_Convenience/README.md#services-and-objects) | Check a native `Mod::GetService<T>` handle before each call. `Mod::FindObject<T>` borrows a World alias. `Mod::BindSaveData` follows the current save slot. |
| Save or connect | `Mod::Extension::FModExtensionSave` and `FModNetworkHandshake` | The game provides save migrations, hooks up the pending connection handshake, and gates gameplay entry. |

When selecting packages explicitly, turn off automatic preparation. Once packages are admitted and you have a valid `Host`, `WorldExtensions`, and matching policies, the startup sequence looks like this (make sure to surface errors from both steps and clean up on failure):

~~~cpp
FString Error;
if (!Host.StartExtensionSession(Selection, Grants, Error))
{
    return false;
}
if (!WorldExtensions.Prepare(MoveTemp(Policy), Error))
{
    WorldExtensions.Stop();
    return false;
}
return WorldExtensions.IsReady();
~~~

## Generated SDK interfaces

For an exported `AScoreBoard` Actor, a Mod includes `ScoreBoard.h` and derives its concrete extension straight from `UScoreBoardModBehavior`. Both type systems share the same class name, and the SDK only generates the operations the game actually published.

| Interface | Calling `GetScore` during `Hook_PostChangeScore` |
| --- | --- |
| Blueprint | Override the published callback, call the inherited node on **Self**, and check the execution pin before reading the output (**Failed** signals invocation failure). |
| Reflected UE C++ in `GameExport` | `GetScore()` returns `TOptional<int32>`, and void operations return a success `bool`—separating invocation success from the business return value. |
| WASM C++20 | `GetScore()` returns `int32` directly and void operations return `void`. An expired binding or denied call can trap; the host tracks the active source and validates every call. |
| Lua (optional) | In `ScoreBoard:Hook_PostChangeScore`, use `self:GetScore()` or `GetScore()` to read the active source. Check the names in `Generated/Game.lua`. |

### Blueprint behavior SDK

`Source/GameExport/Public/` holds the reflected `UModBehavior` subclasses, collected under `<plugin>ModBehaviors.h`. Each generated `ExecuteX()` `BlueprintNativeEvent` forwards to virtual `X()` by default. Automatic Hook and Event overrides take no parameters; when you need payload arguments, use **Register Mod Extension** with a declared contract and compatible function (`0` means success, `-1` indicates an invalid owner, thread, or bridge—keep the returned subscription token).

Borrowed callback views expire as soon as the callback returns; for an independent binding, use an authorized typed Find node, provider, service, or API return value. Manage event listeners with `BindEvent_*` and `UnbindEvent`. An `On` wrapper must call **Next Mod Hook** exactly once, and must never replay a downstream operation that already committed.

### WASM SDK

Under `Native/Include/SDK/Public/`, include the published behavior headers along with `ModInstance.h` (lifecycle), `ModReflection.h` (Mod-owned members), and `ModArchive.h` (field archives). `GameNativeSDK.h` collects generated operations and aliases, and `ModWasmTypes.json` lists recognized parents and callbacks. SDK paths retain the `Native` name. The `Wasm` executor reads `Main.wasm` and its `Program.json` descriptor from the package index.

In WASM, an `On` wrapper calls `Next()` exactly once, and Event overrides are named `Event_<member>()`. Reflect only your Mod's own objects—game interaction goes through published typed calls and opaque bindings. See [WASM examples](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#wasm).

### Lua SDK

The author SDK supplies LuaLS declarations in `Resources/Authoring/<key>/Generated/Game.lua`. Use the published aliases in `Scripts/Lua/`. Game calls require an active callback. A wrapper calls `Mod.Next(...)` once. See [Lua callbacks, object references and services](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModExtensions_Lua/README.md).

## Lifecycle and failures

1. `OnModLoadCompleted` initializes session-wide state; a mount notification alone does not mean any World is ready.
2. Register subscriptions and service offers in `OnModRegister` and bind consumers in `OnModBind`. After publishing the plan, the host invokes declared `OnModWorldReady` callbacks. Each World gets its own instance per concrete behavior class.
3. Drop World references in `OnModWorldClosing`. The GameInstance survives map travel, and `OnModBeforeUnload` runs before final teardown. End the session only after every World has drained.

On `TModResult`, check `IsSuccess()` before calling `GetValue()`, and use `GetError()` for `Mod::API::EError`. Reacquire expired bindings, sort out `PermissionDenied` or `ReadOnly` against host policy, and regenerate on signature mismatch. Package admission errors use a separate enum, `Mod::Loader::ELoadError`.

## Framework internals and migration

Executor factories, generated bridges, slot tables, `ModWasmABI.h`, and wire records are framework internals—stick to the SDK's generated methods. The old native library entry point and host reflection workflow are legacy only. See [Migration](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Migration.md), [Architecture](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Design.md), and [Security](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Security.md).

To build the API reference for another revision, check out that commit or tag, make sure Doxygen 1.18.0 is on `PATH`, run `python Scripts/run_doxygen.py` from the repository root, and open `.tools/api-docs/html/index.html`. See [API documentation](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Development.md#api-documentation).
