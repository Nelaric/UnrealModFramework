<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# UnrealModFramework API

The [published reference](https://docs.nelaric.com/UnrealModFramework/API/) describes framework headers from `main`. Use the game publisher's SDK to determine the actual classes, permissions and callbacks in that release. Links leaving this generated reference open repository pages on `main`. Switch to the matching tag for older installations.

[Documentation](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/README.md) · [Integration](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/GameDeveloperGuide.md) · [Author SDK](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) · [Configuration](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Reference/Configuration.md) · [Tools](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Reference/Tools.md) · [Troubleshooting](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Troubleshooting.md)

## Game integration

Use the class or header name in the reference search. Unless the interface specifies otherwise, perform runtime operations on the Game Thread.

| Task | Public entry point | Contract |
| --- | --- | --- |
| Export a capability | `ExportMetadata`, `ModExportMacros.h` | Mark methods with `MOD_EXPORT_API`, `MOD_EXPORT_HOOK` or `MOD_EXPORT_EVENT`. For graph exports use the Blueprint editor's **蓝图Mod导出** panel. |
| Inspect a download | `Mod::Loader::InspectArchive` in `ModArchiveInspection.h` | Read a stable physical file after runtime configuration initializes. Worker threads are allowed. Inspection checks metadata and hashes without admission or mounting. |
| Admit packages | `Mod::Loader::IModLoaderModule::Get()` in `ModLoader.h` | `LoadPackage` accepts path, bytes or seekable archive. Use `LoadPackageSet` or `LoadDirectory` for a set. Inspect `FLoadResult::Error` and `Detail`. |
| Provide game access | `UModAPIHostSubsystem` in `ModEnv` | Register live providers, retain registrations and open callers in the correct World or local player context. `ModAPI` enforces scope and permissions. |
| Control a World | `UModExtensionSubsystem` in `ModEnv` | Define slots and anchors before `Prepare`. Check its return and `IsReady`, use `GetFailure` or `SetFailureHandler` on failure. Call `Stop` before ending a session. |
| Save or connect | `Mod::Extension::FModExtensionSave` and `FModNetworkHandshake` | The game supplies migrations, integrates the pending connection and gates play. |

For explicit selection disable automatic preparation. With admitted packages, a valid `Host` and `WorldExtensions`, and matching policies, the control flow is as follows. Handle both diagnostics and arrange teardown even after failure.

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

For an exported `AScoreBoard` Actor, the author includes `ScoreBoard.h` and directly derives a concrete extension from `UScoreBoardModBehavior`. The same name exists in two separate type systems. The SDK only generates the operations the game publishes.

| Interface | Calling `GetScore` during `Hook_PostChangeScore` |
| --- | --- |
| Blueprint | Override the published callback. Call the inherited member on **Self**. Follow the outcome pins before reading a value. The **Failed** branch signals invocation failure. |
| Reflected UE C++ in `GameExport` | `GetScore()` returns `TOptional<int32>`. A void operation returns a success `bool`. A returned business value is independent of invocation success. |
| WASM C++20 | `GetScore()` returns `int32` directly. A void operation returns `void`. An invalid binding or rejected call can trap. The host controls the active source and checks each call. |

### Blueprint behavior SDK

`Source/GameExport/Public/` contains the reflected `UModBehavior` descendants. `<plugin>ModBehaviors.h` gathers the behavior headers. A generated `ExecuteX()` Blueprint native event forwards to a virtual `X()` by default. Automatic Hook and Event overrides are parameterless. For payload handling use **Register Mod Extension** with a declared contract and a compatible function. Zero means success, −1 can indicate an invalid owner, thread or bridge. Keep the returned subscription token.

A borrowed view expires on callback return. Use an authorized typed Find node, provider, service or API result for a separate binding. `BindEvent_*` and `UnbindEvent` manage subscriptions. An On wrapper calls **Next Mod Hook** exactly once. A committed downstream operation must never be repeated on error.

### WASM SDK

Under `Native/Include/SDK/Public/`, use the published behavior headers, `ModInstance.h` for lifecycle, `ModReflection.h` for Mod-owned members and `ModArchive.h` for field archives. `GameNativeSDK.h` holds generated operations and aliases. `ModWasmTypes.json` lists recognized parents and callbacks. The name `Native` persists in SDK paths and namespaces. The build emits `Code/Main.wasm`.

An On wrapper uses `Next()` exactly once. Event overrides use `Event_<member>()`. Reflect only your Mod's own objects. The game publishes typed operations and opaque bindings. [Worked examples](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#wasm)

## Lifecycle and failures

1. `OnModLoadCompleted` initializes session state. A mount notification alone cannot establish World readiness.
2. `OnModRegister` supplies subscriptions and services. `OnModBind` resolves consumers. Only WASM lifecycle implementations can declare `OnModWorldReady`. A World behavior has a separate instance per concrete class per World.
3. Release World references in `OnModWorldClosing`. The GameInstance survives travel. `OnModBeforeUnload` precedes final release. End the session after Worlds drain.

For `TModResult` check `IsSuccess()` before `GetValue()` on value results. `GetError()` returns `Mod::API::EError`. Reacquire expired bindings, resolve `PermissionDenied` or `ReadOnly` with the host, and regenerate mismatched signatures. Package admission uses a different enum, `Mod::Loader::ELoadError`.

## Framework internals and migration

Executor factories, generated bridges, slot tables, `ModWasmABI.h` and wire records belong to the framework. Use the SDK's generated methods. The old native library entry and host reflection workflow are historical. [Migration](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Migration.md) · [Architecture](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Design.md) · [Security](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Security.md)

For the reference at another revision, check out that revision, put Doxygen 1.18.0 on `PATH` and run `python Scripts/run_doxygen.py` at repository root. Open `.tools/api-docs/html/index.html`. [API documentation and publishing](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Development.md#api-documentation)
