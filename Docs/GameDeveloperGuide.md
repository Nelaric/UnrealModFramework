<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](GameDeveloperGuide.zh-CN.md)

# Game developer guide

[Documentation](README.md) · [First integration](GettingStarted/GameDeveloper.md) · [Configuration](Reference/Configuration.md) · [FAQ](FAQ.md) · [Troubleshooting](Troubleshooting.md)

The game owns its operations, rules, and releases. UMF takes the capabilities you publish, generates an author SDK from them, and runs admitted Mod implementations against live game objects. Start small with a single operation in a standalone World, and bring in cooked content, multiplayer, or distribution only when your game actually needs them.

[Installation](#install-modframework) · [Exports](#expose-capabilities-and-connect-gameplay) · [SDK](#generate-the-author-sdk) · [Loading](#install-and-admit-packages) · [World](#world) · [Runtime bindings](#runtime-bindings) · [Saves and networking](#persistence-and-multiplayer) · [Distribution](#optional-distribution-extension) · [Release](#release)

## Install ModFramework

You need a UE C++ game project with working Editor and Game targets. Even if your gameplay lives mostly in Blueprints, the source plugin, UHT exporter, and host bindings still require a UE C++ build toolchain (you can author Blueprint exports once host integration is in place). UE 5.6.1 is the development baseline—check [Compatibility](Compatibility.md) before picking a host setup.

**From a release** — Download the [published archive](https://github.com/Nelaric/UnrealModFramework/releases) that matches your build machine. The standard single-platform archive ships only that host's dependencies, while the `-Full` variant adds libraries for other target platforms; both include one host executable under `Tools/`. The source archive ships the raw plugin source. The commands below assume a full repository checkout.

**From a checkout** — Run the two commands for your build host from the repository root:

| Build host | C++20 toolchain | Build ModTool | Export distribution |
| --- | --- | --- | --- |
| Windows x64 | MSVC and Windows SDK | `.\UnrealPlugins\ModFramework\Tools\Build.bat` | `.\Scripts\GetDevelopmentPlugin.bat` |
| Linux x64 | GNU C++ | `sh UnrealPlugins/ModFramework/Tools/Build.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |
| macOS x64 / ARM64 | AppleClang from Xcode or Command Line Tools | `sh UnrealPlugins/ModFramework/Tools/Build.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |

The build script compiles `UnrealPlugins/ModFramework/Tools/build/ModTool/` using the bundled CMake 4.4.5 CLI and your host C++20 toolchain, while UHT loads libclang 21.1.8 and its shared resource headers straight from `UnrealPlugins/ModFramework/Tools/ThirdParty/libclang/`. Both work offline. The export script writes the packaged plugin to `UnrealPlugins/ModFramework/Intermediate/Dist/ModFramework/` with only the host's CMake and libclang packages—your game target can still be a different platform from the build host.

Copy the whole `ModFramework/` folder into `<game>/Plugins/ModFramework/` and enable it in `.uproject` or Plugin Settings, making sure UE only sees a single copy. The development export keeps the tool binary under `Tools/build/ModTool/`. If you need custom Wasmtime builds, see the [Wasmtime dependency guide](../UnrealPlugins/ModFramework/ThirdParty/Wasmtime/README.md).

In every module that declares C++ exports, add this call at the end of its `.Build.cs` constructor:

~~~csharp
ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
~~~

This adds a public dependency on `ExportMetadata`, links `ModAPI` and `ModEnv` as needed, and registers the module for generated source copies. Build the Development Editor target before using the toolbar, and add public dependencies for any types your own public headers expose.

| Game interface | Module dependency |
| --- | --- |
| `UModAPIHostSubsystem`, `UModExtensionSubsystem`, hooks, events, services, saves, and network handshakes | `ModEnv` |
| Game API registry, exported types, object bindings, and permissions | `ModAPI` |
| `IModLoaderModule` and archive mounting | `ModLoader` |

## Configure Mods for the game

Click the **Mod logo** on the Level Editor toolbar to open **Mod 相关设置** (**Project Settings → Mod Framework → 1. SDK 生成**) or jump to [GitHub Issues](https://github.com/Nelaric/UnrealModFramework/issues) via **问题反馈**.

The **Mod Framework** category groups SDK generation, API and event exports, and startup and loading. **实验性** is always last. All pages write to `Config/DefaultGameMod.ini`.

The distribution extension adds five pages. Under **4. 分发平台**, add an instance to **启用的分发平台** and expand **平台实例设置** to configure it. Removing a name leaves its config section intact. Enable platform downloads under **5. 获取与安装**. The remaining pages cover updates and versions, profiles and Mod packs, and multiplayer synchronization.

`Config/DefaultGameMod.ini` holds `[ModSDK]`, `[ModExportMetadata]`, and `[ModLoader]`, while `ProjectID`, `ProjectVersion`, and standard UE packaging settings stay in `Config/DefaultGame.ini`. Lock in a stable game version before shipping any SDK. Here is an example naming a custom SDK:

~~~ini
[ModSDK]
PluginName=ScoreGameModSDK
SDKVersion=1.0.0
NativeNamespace=ScoreGame
~~~

All three keys are optional: the tools infer the plugin name and native C++ namespace automatically, and `SDKVersion` defaults to `0.0.0` (when specified, it must have three numeric parts). Whenever you change these settings, rebuild the host targets and regenerate the SDK. Keep UE's project ID, project version, and packaging settings in their standard engine INI files.

## Expose capabilities and connect gameplay

Project-specific options go under `[ModExportMetadata]` in `Config/DefaultGameMod.ini`—for example, `+APIPermissions=ScoreWrite` registers a custom permission. Publish stable IDs, permissions, and supported signatures for the capabilities you want to expose. C++ export macros live in `ExportMetadata`; make sure your game modules declare UE module dependencies for whichever runtime interfaces they call.

| Export | C++ declaration | Connection |
| --- | --- | --- |
| API | Include `ModExportMacros.h` and tag a public member with `MOD_EXPORT_API`. | Call against the callback source or a registered live provider. Runs synchronously on the Game Thread; express domain results in the API signature. |
| Hook | Tag an instance member with `MOD_EXPORT_HOOK()`. It can be defined inline in the class, inline in a header, or in a `.cpp` file. | Call it along the real gameplay path. `NoPre`, `NoOn`, and `NoPost` turn off individual stages; turning off all three keeps the original function intact and leaves the Hook out of the SDK. |
| Event | Tag the publisher with `MOD_EXPORT_EVENT` on a supported World type, adding `HostEndpoint` to name its endpoint when needed. | Invoke the publisher when the event happens, choosing either immediate dispatch or delivery on the next World tick. |

### C++

For the [scoreboard example](GettingStarted/GameDeveloper.md), put these declarations in the `public` section of the reflected `AScoreBoard` Actor, include `ModExportMacros.h` before `.generated.h`, implement both functions in the owning module, and call `ChangeScore` after `Super::BeginPlay()`:

~~~cpp
MOD_EXPORT_API()
int32 GetScore() const;

MOD_EXPORT_HOOK(NoPre, NoOn)
int32 ChangeScore(int32 Delta);
~~~

`Hook_PostChangeScore` runs after a successful call, and the generated behavior can call `GetScore()` straight on the triggering Actor. To gate an operation behind a permission, add that name to `APIPermissions` and annotate the API—e.g. `MOD_EXPORT_API(Permissions = (ScoreWrite))`—then hand out actual grants at admission or session start. Be careful with class-wide `MOD_EXPORT_CLASS`: `ExportPublic` is the default, `ExportPrivate` is opt-in, and data fields are never exported.

Automatic C++ Hooks work on non-`const` instance methods with any number of SDK-encodable parameters and either `void` or an SDK-encodable return type. Any unsupported type triggers a diagnostic right at the declaration naming the function and offending parameter or return type.

Stick to fixed-width scalars for cross-language contracts. Published C++ APIs also support bounded UTF-8 `FString` inputs (by value or `const` reference) and supported object projections. Treat object identity as opaque and only expose a projected view when callers actually need it. Generator diagnostics will flag unsupported outputs, overloads, and ambiguous names.

If you want a separate notification instead of (or alongside) a Hook, declare a World Event on the Actor. Below is an example with an explicit endpoint—include `ModExtension.h`, trigger the generated publisher when the score changes, and store the endpoint on the source object:

~~~cpp
MOD_EXPORT_EVENT(HostEndpoint = ScoreEndpoint, PublishRule = NextTick)
void ScoreChanged(int32 Value);

private:
Mod::Extension::FEndpoint ScoreEndpoint;
~~~

Pick `Immediate` when delivery has to finish synchronously; with `NextTick`, keep the source object alive and plan for queue limits. Events default to server authority. See [dispatch semantics](Design.md#dispatch-hooks-and-events).

### Blueprint

Blueprint exports are gathered from your project plus enabled project and external plugins. Open **蓝图Mod导出**, create an independent declaration, and configure its scope, signature, and permissions. Implement APIs inside their implementation graph, and wire **Hook Point** or **Publish Event** into your gameplay graph (supplying the original logic for Hooks). Compile and save when done—only connected Hook and Event declarations in saved assets are exported. Keep published IDs intact if you move or rename assets. Blueprint instance APIs support scalar inputs and scalar or void outputs; stick to the payload and operation combinations supported by the generated SDK.

## Build the host

Build the Editor or Game target from your IDE or with standard UE build scripts. UBT passes the registered project and plugin modules for the active target, and UMF generates their bindings and stages compiler inputs under `Intermediate/ModTools/Sources` (including `.cpp` files sitting next to each module's `.Build.cs`).

During builds, UHT invokes `ModTool header generate --request GenerationRequest.json` to validate active C++ and saved Blueprint exports and prepare the C++ Hook sources. Fix any diagnostics at the reported source line. The packaged plugin finds `ModTool` and `libclang` automatically; to override them, set `UMF_MOD_TOOL_EXECUTABLE` for a local ModTool binary, or point `UMF_MHT_LIBCLANG` and `UMF_MHT_CLANG_RESOURCE_DIR` at a matching libclang library and resource directory.

To run lexical checks on declarations and options manually, use `ModTool header scan --project Game.uproject --metadata-options MetadataOptions.json`. The commandlet below (run with the matching Editor) writes those options to `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json` by default, and the host build reads the generated artifact manifest:

~~~text
UnrealEditor-Cmd "<game.uproject>" -run=ModExportOptions -unattended
~~~

## Enable Lua for the game (optional)

To support Lua Mods, copy [`ModExtensions_Lua`](../UnrealPlugins/ModExtensions_Lua/README.md) from the matching source revision into `<Game>/Plugins/ModExtensions_Lua/`, next to `ModFramework/`. Enable it in the game project, rebuild the host and generate a new author SDK. Use the same executors on every target covered by that SDK. A game that only supports the built-in WASM and Blueprint executors can skip this step.

The plugin bundles Lua. Authors use the game SDK and put their scripts in `Scripts/Lua/`. The generated `Resources/Authoring/<key>/Generated/Game.lua` file supplies editor hints. Distribute the resulting `.mod` to players.

## Generate the author SDK

1. In the game's Level Editor toolbar, click the **Mod logo** and select **生成 Mod SDK**. The Editor saves the project and invokes a single `ModTool sdk build-author-sdk` command using the open project's source, assets, and plugins. When the completion notification pops up, open the ready-to-copy plugin in `Saved/ModTools/DevelopmentSDK/<platform>/<plugin>`.
2. Copy that plugin folder into the standalone Mod project's `Plugins/` directory, open the Mod project, and click **打包Mod** on the toolbar. Packaged `.mod` files land in `Saved/PackagedMods/`.

Make sure you copy the **entire** output directory opened by the notification. `Manifest.json` records the Editor identity, signatures, and capabilities such as `wasmSdkGenerated`, `wasmToolchainIncluded`, and `blueprintBehaviorsBuilt`. WASI SDK 33 can be provisioned by the tool or supplied via `WASI_SDK_PATH`. Keep in mind that a clean SDK build only confirms generation—it doesn't guarantee a packaged game will load the resulting Mod.

### Publish Blueprint behavior parents

The author plugin ships the reflected `GameExport` module. For `AScoreBoard`, authors see **ScoreBoard Mod Behavior** in Blueprints and `UScoreBoardModBehavior` in `ScoreBoard.h` (the WASM SDK aliases that same class name to its own type). Blueprint projections keep their full name, such as `BP_ScoreBoard.h`. Make sure your game includes the matching host classes before accepting cooked behaviors—the versioned release bundle outputs the host plugin variant separately from the toolbar's author SDK. See [Release steps](Reference/Tools.md) and the [Mod author guide](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#create-a-mod-behavior-blueprint).

## Install and admit packages

By default, the loader scans for top-level `.mod` files. If you bind `StartupPackageSource()`, it takes precedence even when it returns an empty list, bypassing both the local startup toggle and directory watching. For strictly manual loading, disable `bLoadAtStartup` **and** make sure no startup source provides paths.

| Host | Directory for top-level `.mod` files |
| --- | --- |
| Windows and Linux | `Mods/` beside the actual game executable |
| macOS packaged | `FPlatformProcess::UserSettingsDir() / <game project> / Mods` |
| iOS / iPadOS | `FPaths::ProjectSavedDir() / TEXT("Mods")` |
| Android | `FPaths::ProjectPersistentDownloadDir() / TEXT("Mods")` |
| Windows PIE | `<game>/Binaries/Win64/Mods/` |

To test **cooked** content in Windows PIE, turn on **Allow Cooked Content in the Editor**, and launch with `-UsePaks` (for Pak) or `-UsePaks -UseIoStore` (for IoStore). If you need to load unversioned cooked assets in the Editor, add `s.AllowUnversionedContentInEditor=1` under `[ConsoleVariables]` in `Config/DefaultEngine.ini`. Program-only packages skip container mounting altogether.

When the distribution extension is enabled, `ModManagement` tracks installed Mods and the active profile, then passes the selected paths and versions to `ModLoader`. `ModEnv` locks in that selection and starts the executors for the GameInstance. A Mod ID is the 32 lowercase hex digits of the author project's `[Mod] Guid`. Custom loaders can use `FLoadPolicy::Selection` at runtime to choose enabled Mods, required Mods and specific versions or archives.

**Default community loading requires no `[ModLoader]` settings.** The local scan selects eligible top-level `.mod` files. Imports and platform downloads use the same loader after the game or an active profile selects the files. The optional distribution plugin controls acquisition and updates. See [player installation](GettingStarted/Player.md).

Every implementation declares its class ID, direct SDK parent, scope, executor, entry point and callbacks. The host checks archive integrity, the cook target when present, gameplay contracts and grants. If the game lacks an executor required by a mixed Mod, the entire plan can fail. Games with source restrictions must [apply them before loading](Security.md#when-a-game-requires-approval).

The game controls where players download or import Mods, which ones are enabled, and when they load. Finish downloading on the game side, then call `Mod::Loader::IModLoaderModule::Get().LoadPackage(Input, Policy)` on the Game Thread using one of the three input forms below. Downloads can happen asynchronously, while `LoadPackage` itself is synchronous:

| Input | Usage |
| --- | --- |
| `const FString&` | Path to a local `.mod` file readable by the game. |
| `TConstArrayView<uint8>` | Complete archive bytes in memory—keep the buffer alive and unmodified until the call returns. |
| `FArchive&` | Reads from the current `Tell()` position through `TotalSize()`. Give the loader exclusive access to a readable, seekable stream during the call; if it fails to seek back to the original position, mounting fails. |

All three overloads take the same `FLoadPolicy`. Game and SDK compatibility is checked against the installed game's versions or your configured version ranges; host platform, architecture, cook platform, UE patch version, and content backend only have to match when the package includes cooked content. Keep unencrypted cooked content under its own package root—root or path collisions are rejected during admission.

To load a single package explicitly, pass a game-owned path and policy on the Game Thread as shown below. For a set of interdependent Mods, pass all paths together to `LoadPackageSet` and check **every** result. Keep the policy aligned with startup settings, because a default-constructed `FLoadPolicy` in C++ does not read the INI:

~~~cpp
#include "ModLoader.h"

bool LoadSelectedMod(const FString& Path, const Mod::Loader::FLoadPolicy& Policy)
{
    const auto Result = Mod::Loader::IModLoaderModule::Get().LoadPackage(Path, Policy);
    if (!Result.IsSuccess())
    {
        UE_LOG(LogTemp, Warning, TEXT("Mod load failed (%d) %s"),
               static_cast<int32>(Result.Error), *Result.Detail);
        return false;
    }
    return true;
}
~~~

Call `GetStartupResults()` to inspect startup diagnostics. Directory watchers can spot new files on disk, though active sessions keep their mounted set pinned and replacing an already-mounted Mod may require restarting the process. See [Configuration](Reference/Configuration.md), [Security](Security.md), and [Troubleshooting](Troubleshooting.md).

## World

### Integrate Mod startup and World readiness

1. Once startup scanning admits the selected packages and the API host is up, UMF starts the default GameInstance Mod session. If your game chooses its package set or grants dynamically, set `bPrepareWorldAtStartup=False` and call `UModAPIHostSubsystem::StartExtensionSession` with your selection before preparing the first World. Persistent Mod instances receive their load-complete callback once per session.
2. For the core World plan, register live World providers, startup content slots and required Patch anchors on the Game Thread before preparation. The optional [runtime bindings](#runtime-bindings) can also be added later. On the default standalone path, the World subsystem's `OnWorldBeginPlay` calls `UModExtensionSubsystem::Prepare` before GameMode starts actors. With a custom World policy, call `Prepare` before the first gameplay call that Mods can affect. If your game requires the Mod plan to succeed before starting, check `IsReady` prior to `Super::StartPlay`, and use `SetFailureHandler` or `GetFailure` to surface errors. Inside C++ `BeginPlay`, run initialization Hooks that bind the Actor after `Super::BeginPlay()` returns.
3. At multiplayer login, check the base game release, generated contracts and Mod GUIDs in load order. Wait for the client's ready-plan acknowledgment before allowing Join. For saves, validate the base game release and required Mod GUIDs and migrate data and references before applying World effects.
4. On shutdown, call `Stop` to block new callbacks, drain in-flight ones, and drop game-owned references. GameInstance Mod state persists across map travel, while World bindings have to be reacquired in the new World. Once every World has drained, call `EndExtensionSession`; the runtime releases Mod instances before freeing package leases.

### Providers and permissions

Callbacks already have access to their bound source object. To expose a standalone World provider, call `UModAPIHostSubsystem::RegisterWorldProvider(TypeId, Instance)` with a live instance of the exported type, check `IsSuccess()`, store the returned `FRegistration`, and keep the object alive. The two subsystems live at `/Script/ModEnv.ModAPIHostSubsystem` and `/Script/ModEnv.ModExtensionSubsystem`.

To expose named object operations, populate `FWorldPolicy::NativeObjects` before `Prepare`. Give each alias its exact exported World `TypeId` and a permission ID (used if you have a custom grant policy). Setting a weak `Object` lets both the WASM SDK and reflected Blueprint behaviors look it up via typed Find nodes; setting an explicit `FSoftClassPath` allows loading an approved class (including Blueprints). Use `bCreate` to permit constructing plain `UObject`s, `bRetain` for strong leases, and `bReadOnly` to decide whether exported APIs may mutate the object. Every use is checked against the registered projection, the current World, and active grant rules.

For an exported local-player provider, add an alias under `NativePlayers` with its exact type, the target local player, and a permission ID. `FGamePlayer` in the SDK rides on the existing player scope and provider registry, and revokes the old context whenever the player or controller changes.

Leaving `FLoadPolicy::Grants` empty permits all published capabilities. As soon as the map has any entries, unlisted Mod IDs get an empty grant set at load time; session overrides can then be set explicitly per Mod. Read [grant precedence](Security.md) before enabling third-party Mods.

### Runtime bindings

For a character that can spawn or respawn during play, use the optional [ModExtensions_Convenience plugin](../UnrealPlugins/ModExtensions_Convenience/README.md). It runs in the game. Authors keep using the game's SDK and the existing packager.

1. Copy `UnrealPlugins/ModExtensions_Convenience/` from the matching checkout into `<Game>/Plugins/` alongside `ModFramework/`. Enable `ModExtensions_Convenience` in the game project.
2. For calls made only in a `.cpp` file, add `PrivateDependencyModuleNames.Add("ModConvenience");` in the game module's `.Build.cs`. Use a public dependency if public headers expose its types.
3. Include `ModConvenience.h` in the implementation file. Call on the Game Thread with a live World context.

Suppose `DefaultMesh` holds the game's original skeletal mesh. When a character in a ready World chooses its visible mesh, it can use one expression.

~~~cpp
GetMesh()->SetSkeletalMesh(Mod::ContentSlot(this, TEXT("Body/Hero"), DefaultMesh));
~~~

This lookup returns the current selection. Before readiness it returns `DefaultMesh`. To receive a later selection, initialize a `TObjectPtr<USkeletalMesh> BodyMesh` field to the original mesh and bind it once per character.

~~~cpp
Mod::BindContentSlot(this, &ThisClass::BodyMesh, TEXT("Body/Hero"));
~~~

The binding updates the field. Apply `BodyMesh` to the component when the game refreshes the outfit. The game still owns skeleton compatibility and animation setup. Use `Mod::UnbindContent(this, &ThisClass::BodyMesh)` to stop following the selection.

Give authors the key `Body/Hero`, the expected mesh type and the rig requirements. The package needs the cooked asset at `Content/UMF/Slots/Body/Hero.uasset` in the author project and the `Content.Body` grant. The [author example](../UnrealPlugins/ModExtensions_Convenience/README.md#author-asset-convention) shows how to include the asset in the build. Keep this dynamic entry out of the core `content` array. An existing core decision for the same key takes precedence.

For a vehicle created during play, `Mod::AttachAnchor(VehicleBody, TEXT("Roof"))` opens an attachment point on that component. The [plugin guide](../UnrealPlugins/ModExtensions_Convenience/README.md#patches-and-data) covers cleanup, data containers, services and object access.


### Content, Patches and services

Use the core interfaces below when the game must set allowed actions, validate individual candidates or require a Patch before gameplay starts.

1. **Content** — Before `Prepare`, set up a `Mod::Extension::FContentSlot` with its asset class, optional base entries, and allowed actions, then register it with `DefineContentSlot`. For the `Badges` example in the SDK guide, accept `UTexture2D` and allow `bAllowProvide`. Once ready, call `ResolveContent(TEXT("Badges"), TEXT("HighScore"))` wherever the UI picks its texture, check `Status` (`Available`, `Disabled`, or `Missing`) before using `Path`, and hold a UE reference while displaying it. `Candidates` and `bUsedFallback` tell you how the slot resolved.
2. **Patch** — Register anchors via `RegisterAnchor` with their level, transform, permission, and allowed effects so spawned Actors, component attachments, and data registrations stay within approved bounds. Read registered patch data with `ResolvePatchData`, and unregister anchors when their level unloads. Actor and component effects require authority.
3. **Service** — Publish a supported service type. The providing Mod declares the service and either registers it during **On Mod Register** or backs it with a Patch Actor. Consuming Mods specify the provider's GUID and compatible version, acquire the service during **On Mod Bind**, and reacquire it after map travel.

Here is how a game opens an optional texture slot before World preparation—check the return value and handle rejection right there:

~~~cpp
#include "Engine/Texture2D.h"
#include "ModExtensionSubsystem.h"

bool DefineBadgeSlot(UModExtensionSubsystem& Extensions)
{
    Mod::Extension::FContentSlot Slot;
    Slot.AssetType = UTexture2D::StaticClass();
    Slot.bAllowProvide = true;
    Slot.bRequired = false;
    Slot.bLoadOnDemand = true;
    return Extensions.DefineContentSlot(TEXT("Badges"), MoveTemp(Slot));
}
~~~

Register this slot once per World on the Game Thread (note that required slots cannot use on-demand loading). The matching [author declaration](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#declare-and-bind-extensions) supplies a new entry ID, and a restricted Mod needs the `Content.Badges` grant. To allow replacing a base entry, enable `bAllowReplace` and provide a default for that ID; replacing an entry provided by another Mod also requires `bAllowReplaceProvided` and a required dependency on that provider.

Only package assets you have the rights to redistribute. For your own game content, expose stable IDs, content slots, or approved aliases and cook the base assets with the game. SDK generation transfers the public contract rather than exporting copies of your game assets; Mod assets live in the author project and mount under `/Mod_<guid>/`.

## Persistence and multiplayer

With `ModConvenience` enabled, [slot helpers](../UnrealPlugins/ModExtensions_Convenience/README.md#saves) save the UE payload together with bound fields. Use the plugin to read slots it writes. For standard connections, [`Mod::EnableNetworkHandshake(this)`](../UnrealPlugins/ModExtensions_Convenience/README.md#networking) checks identity at login and compares World plans **after PostLogin**. For games that must complete verification before Join, follow the pending-connection flow below.

Use `Mod::Extension::FModExtensionSave` as the snapshot boundary for game saves. Call `Capture` on a ready World, save via `WriteNewFile` while keeping the previous slot intact, and load with `ReadFile`. Call `GetMissingMods` to see what's missing so you can select packages before preparing the next World. Use `FWorldPolicy::ValidatePreparation` to check save admission and `StageSavedState` to migrate a copy before World effects run. `FModSavePolicy` handles block versions, step-by-step migrations, reference validation, and exemptions for older releases—preserving optional blocks while rejecting missing required data. Note that a WASM field archive on its own does not write a game save.

For multiplayer, prepare Worlds explicitly and integrate `Mod::Extension::FModNetworkHandshake` on the Game Thread:

1. Append `MakeLoginOption` to the client's login string. On the ready server, call `VerifyLogin` and `SendPlan` before Welcome.
2. On the pending client connection, call `ReceivePlan`, check for errors, verify the peer and map via `GetExpectedPlan`, and pass its digest into `FWorldPolicy::ExpectedGameplayDigest`.
3. Once the client World is ready, call `ConfirmPlan`. Only allow Join after `ReceiveAcknowledgment` recognizes the reply with `bAccepted == true`. Call `Reset` on pending state whether the handshake finishes or fails. Replication and reconnection remain the game's responsibility.

## Optional distribution extension

Copy `ModExtensions_Distribution/` from the same release archive or development `Dist/` folder into `<game>/Plugins/ModExtensions_Distribution/` and enable it. It sits alongside `ModFramework` as a sibling plugin—if your game only needs local Mod loading, you can install `ModFramework` by itself.

Here is an example Steam Workshop setup in `Config/DefaultGameMod.ini` (assuming Steam is available on the target platform):

~~~ini
[ModDistribution]
bEnablePlatformDownloads=True
bEnableLocalModPlacement=True
bEnableModImport=True
+EnabledProviders=Workshop
DefaultProvider=Workshop

[ModDistribution.Provider.Workshop]
Type=Steam
LoginMode=Auto
~~~

The extension registers Steam Workshop automatically when `SteamShared` and the Steamworks SDK are present (supporting Win64, Linux, and Mac clients, with the host handling Steam init and callbacks). Even without `OnlineSubsystem`, mod.io can still run using game-supplied sessions. Other built-in options include `Modio`, `Nexus`, HTTP, and custom providers. To build a custom provider plugin, depend on `ModExtensions_Distribution`, link `ModDistribution`, and register a factory through `Mod::Distribution::RegisterProviderFactory`. Set `LoginMode=Auto` to reuse platform sessions, or `Explicit` with `SetSession` / `SetSessionService` to supply your own login—never store user credentials in INI files.

Link `ModManagement` for installation tracking, profiles, `UModImportTask::ImportMod(ModPath)`, and file-picker bridges (accepting readable file paths, authorized Android content URIs, or retained Apple picker references). It refreshes the inventory after manual file changes and feeds the active startup paths into `ModFramework`. Editor-side online publishing lives in `ModPublishing`.

## Release

1. Freeze your game identity and API contract, then generate the versioned release bundle from matching host artifacts. Install `Host/Plugins/<plugin>/` into the game, enable it, and rebuild so the final Game binary links that runtime. Keep the author SDK variant out of the game project.
2. Package your Development or Shipping Game with your chosen Pak or IoStore backend, keeping the original link receipt, staged project, and `Releases/<version>/<cook platform>/AssetRegistry.bin`. Match the release folder's version to the game's project version.
3. Run [ModTool release publication](Reference/Tools.md) to emit the release metadata and standalone author SDK. Ship the metadata with your game, and hand authors the matching Editor/target details, permission list, install policy, and a way to trigger each documented example.

Mobile builds target ARM64 devices only. Run the SDK release tool against the staged game project before packaging the APK or IPA, and make sure the version file it writes under `Content` is included in the package:

- **Android** uses the link receipt from the original ARM64 `.so` and writes `ModRuntimeRelease.json`.
- **iOS / iPadOS** uses the link receipt from the Mac that linked the device executable and writes `modruntimerelease.json`.

Before generating the SDK, the game developer can turn on **Project Settings → Mod Framework → 实验性 → 启用跨平台 Mod**. By default, authors cook assets for each target. Enabling the option builds an SDK that packages portable assets automatically, including their complete migrated sources. Regenerate the SDK and rebuild the matching game after a change. Program-only packages work the same way in both modes. See the [compatibility matrix](Compatibility.md).

## Check the end-to-end release

1. Copy the generated SDK plugin into a clean Mod project's `Plugins/` folder, open it in the matching Editor, and add an asset or map under `Content/`.
2. To verify an Event, create a concrete Blueprint subclassing **Mod Instance** in `Content/`. Inside **On Mod Register**, call **Register Mod Extension** with an Event ID from the SDK and a matching observer. At the project root, save `Extensions.json` containing `{"schemaVersion":3,"contracts":[{"id":"<published-event-id>"}]}` (with the real ID)—the SDK reads it and fills in the signature. Fire the Event in game and verify the Mod receives it.
3. Click **打包Mod**. A fixed cook prompts for the asset target and adds its platform and architecture to the filename. Portable and program-only Mods have no target suffix. Check `Saved/PackagedMods/` for the artifact and `Saved/ModPackaging/<task>/` for the log and result.
4. Install the `.mod` into the matching staged game and test the full loop: admission, asset discovery and loading, materials, World behavior, at least one unauthorized or incompatible rejection case, and clean shutdown. Verify WASM calls, Blueprint calls, multiplayer, and saves separately if you use them. Record the exact engine build, architecture, configuration, content backend, and renderer you tested—link, Cook, and archive checks each only cover their own stage.

For the full manifest and callback workflow on the author side, see the [Mod author guide shipped with the SDK](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md).
