<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](GameDeveloperGuide.zh-CN.md)

# Game developer guide

[Documentation](README.md) · [First integration](GettingStarted/GameDeveloper.md) · [Configuration](Reference/Configuration.md) · [FAQ](FAQ.md) · [Troubleshooting](Troubleshooting.md)

The game owns the operations, rules and release. UMF generates an SDK from the capabilities you publish and runs admitted implementations against the active game objects. Begin with one operation in a standalone World. Add content, multiplayer or distribution only when the game uses them.

[Installation](#install-modframework) · [Exports](#expose-capabilities-and-connect-gameplay) · [SDK](#generate-the-author-sdk) · [Loading](#install-and-admit-packages) · [World](#world) · [Saves and networking](#persistence-and-multiplayer) · [Distribution](#optional-distribution-extension) · [Release](#release)

## Install ModFramework

Use a UE C++ game project with a working Editor target and a game target. You can author exports in Blueprints after host integration. The source plugin, UHT exporter and host bindings need a UE build toolchain even if gameplay lives in graphs. UE 5.6.1 is the development baseline. See [compatibility](Compatibility.md) before choosing a host.

**From a release** — Match the [published archive](https://github.com/Nelaric/UnrealModFramework/releases) to the build machine. The single-platform archive keeps that host's dependencies. Choose its `-Full` variant for other target libraries. Both supply one host executable under `Tools/`. The source archive contains plugin sources. The commands below assume a full repository checkout.

**From a checkout** — Run both commands for your host from the repository root.

| Build host | C++20 toolchain | Build ModTool | Export distribution |
| --- | --- | --- | --- |
| Windows x64 | MSVC and Windows SDK | `.\UnrealPlugins\ModFramework\Tools\Build.bat` | `.\Scripts\GetDevelopmentPlugin.bat` |
| Linux x64 | GNU C++ | `sh UnrealPlugins/ModFramework/Tools/Build.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |
| macOS x64 / ARM64 | AppleClang from Xcode or Command Line Tools | `sh UnrealPlugins/ModFramework/Tools/Build.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |

The build script uses the bundled CMake 4.4.5 CLI and the host C++20 toolchain to build `UnrealPlugins/ModFramework/Tools/build/ModTool/`. UHT reads libclang 21.1.8 and its shared resource headers directly from `UnrealPlugins/ModFramework/Tools/ThirdParty/libclang/`. Both dependencies are available offline. The export command writes the plugin to `UnrealPlugins/ModFramework/Intermediate/Dist/ModFramework/` and includes only the host packages for CMake and libclang. The game target can differ from the build host.

Copy the entire `ModFramework/` folder to `<game>/Plugins/ModFramework/`. Enable `ModFramework` in the `.uproject` or plugin settings. Keep a single installation visible to UE. The development export keeps the tool under `Tools/build/ModTool/`. For custom Wasmtime builds see the [dependency guide](../UnrealPlugins/ModFramework/ThirdParty/Wasmtime/README.md).

Add this line at the end of the `.Build.cs` constructor for each module that declares C++ exports.

~~~csharp
ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
~~~

This adds a public `ExportMetadata` dependency, links `ModAPI` and `ModEnv` if needed and registers the module for generated source copies. Build the Development Editor target before using the toolbar. Add public dependencies for types exposed by your own public headers.

| Game interface | Module dependency |
| --- | --- |
| `UModAPIHostSubsystem`, `UModExtensionSubsystem`, hooks, events, services, saves and network handshakes | `ModEnv` |
| Game API registry, exported types, object bindings and permissions | `ModAPI` |
| `IModLoaderModule` and archive mounting | `ModLoader` |

## Configure Mods for the game

In the game project's Level Editor toolbar, click the **Mod logo**. Choose **Mod 相关设置** to open **Project Settings → Plugins → Mod Framework**, or **问题反馈** to open [GitHub Issues](https://github.com/Nelaric/UnrealModFramework/issues).

Both pages save changes to `Config/DefaultGameMod.ini`. With the extension enabled, open **Project Settings → Plugins → Mod Distribution**, add an instance name under **启用的分发平台** and expand **平台实例设置** to configure it. Removing the name leaves its configuration section intact.

The game uses `Config/DefaultGameMod.ini` for `[ModSDK]`, `[ModExportMetadata]` and `[ModLoader]`. Keep `ProjectID`, `ProjectVersion` and UE packaging settings in `Config/DefaultGame.ini`. Set a stable game version before distributing any SDK. For a named SDK, the following is an example.

~~~ini
[ModSDK]
PluginName=ScoreGameModSDK
SDKVersion=1.0.0
NativeNamespace=ScoreGame
~~~

All three fields are optional. The tools infer the plugin name and native C++ namespace. The SDK version defaults to `0.0.0` and must have three numeric components when specified. Rebuild the host targets and regenerate the SDK after changing these settings. Keep the UE project ID, project version and packaging settings in their standard engine locations.

## Expose capabilities and connect gameplay

Set project-specific choices in the `[ModExportMetadata]` section of `Config/DefaultGameMod.ini`. For example, `+APIPermissions=ScoreWrite` adds a permission choice. Publish stable IDs, permissions and supported signatures for the capabilities the game will expose. The C++ export markers are in `ExportMetadata`. Declare UE module dependencies for the interfaces your game uses.

| Export | C++ declaration | Connection |
| --- | --- | --- |
| API | Include `ModExportMacros.h` and mark a public member with `MOD_EXPORT_API`. | Use the callback source or register a live provider. Calls run synchronously on the game thread. Define business results in the API signature. |
| Hook | Mark an instance member with `MOD_EXPORT_HOOK()`. Define it inside the class, inline in a header, or in a `.cpp` file. | Call it in the real gameplay path. `NoPre`, `NoOn` and `NoPost` disable individual stages. Disabling all three keeps the original operation and omits the Hook from the SDK. |
| Event | Mark the publisher with `MOD_EXPORT_EVENT` on a supported World type. Use `HostEndpoint` to name its endpoint when needed. | Call the publisher when the fact occurs. Select immediate delivery or delivery on a World tick. |

### C++

For the [scoreboard example](GettingStarted/GameDeveloper.md), place these declarations in the public section of the reflected `AScoreBoard` Actor. Include `ModExportMacros.h` before the generated header. Implement both members in the owning module and call `ChangeScore` after `Super::BeginPlay()`.

~~~cpp
MOD_EXPORT_API()
int32 GetScore() const;

MOD_EXPORT_HOOK(NoPre, NoOn)
int32 ChangeScore(int32 Delta);
~~~

`Hook_PostChangeScore` observes a successful operation. The generated behavior can call `GetScore()` on the current source. To restrict an operation, add its permission to `APIPermissions` and mark the API, for example `MOD_EXPORT_API(Permissions = (ScoreWrite))`. Set actual grants at admission or session start. Review broader `MOD_EXPORT_CLASS` selections carefully. `ExportPublic` is the default, `ExportPrivate` is explicit and fields are excluded.

C++ automatic Hooks accept non-`const` instance members with any number of SDK-encodable parameters and a `void` or SDK-encodable result. An unsupported type produces a diagnostic at the declaration that identifies the function and its parameter or return type.

Prefer fixed-width scalars for cross-language contracts. Published C++ APIs can accept bounded UTF-8 `FString` inputs by value or const reference and supported object projections. Keep object identity opaque. Ask for a projected view only when the consumer needs it. Follow generator diagnostics for unsupported outputs, overloads and ambiguous names.

For a separate notification, declare a World Event on the Actor. The following illustrates the declaration shape with an explicit endpoint. Include `ModExtension.h`, connect the generated publisher to the gameplay change, and keep the endpoint on the source.

~~~cpp
MOD_EXPORT_EVENT(HostEndpoint = ScoreEndpoint, PublishRule = NextTick)
void ScoreChanged(int32 Value);

private:
Mod::Extension::FEndpoint ScoreEndpoint;
~~~

Use `Immediate` if delivery must finish synchronously. For `NextTick` keep the source alive and handle queue limits. Server authority is the default for Event declarations. See [dispatch semantics](Design.md#dispatch-hooks-and-events).

### Blueprint

Blueprint exports are collected from the project and its enabled project or external plugins. Open **蓝图Mod导出**, create the independent declaration, and set scope, signature and permissions. Implement an API in its implementation graph. Connect **Hook Point** or **Publish Event** in the gameplay graph, and supply original behavior for a Hook. Compile and save the assets. Only connected Hook and Event declarations from saved assets are exported. Preserve published identities when moving or renaming assets. Blueprint instance APIs accept scalar inputs and scalar or void results. Use the generated SDK's supported payload and operation combinations.

## Build the host

Build the Editor or Game target from the IDE or with the stock UE build scripts. UBT supplies the registered project and plugin modules for the current target. The framework generates their bindings and stages compiler inputs under `Intermediate/ModTools/Sources`, including `.cpp` files beside each module's `.Build.cs`.

UHT runs `ModTool header generate --request GenerationRequest.json` to validate active C++ and saved Blueprint exports and prepare the C++ Hook sources. Fix diagnostics at the indicated source location. The distribution locates ModTool and libclang automatically. Set `UMF_MOD_TOOL_EXECUTABLE` to use a local ModTool build. Specify a matching library and resource directory with `UMF_MHT_LIBCLANG` and `UMF_MHT_CLANG_RESOURCE_DIR` when replacing libclang.

For lexical diagnostics on declarations and options, run `ModTool header scan --project Game.uproject --metadata-options MetadataOptions.json`. The matching Editor's commandlet below writes the options to `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json` by default. The host build consumes the generated artifact manifest.

~~~text
UnrealEditor-Cmd "<game.uproject>" -run=ModExportOptions -unattended
~~~

## Generate the author SDK

1. In the game project's Level Editor toolbar, click the **Mod logo** and choose **生成 Mod SDK**. Wait for the completion notification. The Editor saves the project and calls one `ModTool sdk build-author-sdk` command, which uses the open project's source, assets, and plugins. The notification opens the copy-ready plugin in `Saved/ModTools/DevelopmentSDK/<platform>/<plugin>`.
2. Copy the plugin into the standalone Mod project's `Plugins/` directory. Open the Mod project and click **打包Mod** in the toolbar. Find the result in `Saved/PackagedMods/`.

Use the notification to select the **whole** output directory. `Manifest.json` records the Editor identity, signatures and capabilities including `wasmSdkGenerated`, `wasmToolchainIncluded` and `blueprintBehaviorsBuilt`. Provision WASI SDK 33 through the tool or point `WASI_SDK_PATH` at the extracted installation. SDK generation alone cannot establish that a packaged game loads the result.

### Publish Blueprint behavior parents

The author plugin supplies the reflected `GameExport` module. For `AScoreBoard` the author sees **ScoreBoard Mod Behavior** and `UScoreBoardModBehavior` in `ScoreBoard.h`. The WASM SDK uses that class name as an alias for its own representation. A Blueprint projection keeps its full name, for example `BP_ScoreBoard.h`. Confirm the game includes the matching host classes before accepting cooked behaviors. The versioned bundle supplies the host variant separately from the toolbar's author output. [Release steps](Reference/Tools.md) · [Mod author guide](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#create-a-mod-behavior-blueprint)

## Install and admit packages

By default the loader scans top-level `.mod` files. A bound `StartupPackageSource()` takes precedence, even with an empty selection. It bypasses the local startup switch and directory watch. For manual-only loading disable `bLoadAtStartup` **and** make sure no startup source supplies paths.

| Host | Directory for top-level `.mod` files |
| --- | --- |
| Windows and Linux | `Mods/` beside the actual game executable |
| macOS packaged | `FPlatformProcess::UserSettingsDir() / <game project> / Mods` |
| iOS / iPadOS | `FPaths::ProjectSavedDir() / TEXT("Mods")` |
| Android | `FPaths::ProjectPersistentDownloadDir() / TEXT("Mods")` |
| Windows PIE | `<game>/Binaries/Win64/Mods/` |

For **cooked** content in Windows PIE, enable **Allow Cooked Content in the Editor**. Use `-UsePaks` for Pak or `-UsePaks -UseIoStore` for IoStore. To load unversioned cooked assets, set `s.AllowUnversionedContentInEditor=1` in `[ConsoleVariables]` of `Config/DefaultEngine.ini`. Pure WASM skips container mounting.

With the extension enabled, `ModManagement` maintains the installation inventory and active profile and gives the selected paths and versions to `ModLoader`. `ModEnv` pins that selection and activates the executors for the GameInstance. Use the 32 lowercase hexadecimal digits of the author project's `[Mod] Guid` as the Mod ID. Select a release with `+PinnedVersions=<ModId>=<version>`. Packages with UE assets still require approval of the platform file's SHA-256.

The `.mod` archive lists each implementation by class ID, direct SDK parent, scope, executor, entry and callbacks. Supply WASM, cooked Blueprint behaviors or both. The host validates the cook target, archive, gameplay contracts and grants. Failure to prepare a required implementation rejects the plan for the whole package.

The game developer chooses where players can download or import Mods, which Mods to enable and when to load them. Complete the download on the game side, then call `Mod::Loader::IModLoaderModule::Get().LoadPackage(Input, Policy)` on the Game Thread. Choose one input per load. Downloads can run in the background. The load call is synchronous.

| Input | Usage |
| --- | --- |
| `const FString&` | Pass the path to a local `.mod` file the game can read. |
| `TConstArrayView<uint8>` | Pass the complete archive. Keep the bytes alive and unchanged until the call returns. |
| `FArchive&` | The loader reads from the current `Tell()` position to `TotalSize()`. Give it exclusive access to a readable, seekable stream during the call. If it cannot restore the original position, mounting fails. |

All three inputs use the same `FLoadPolicy`. Game and SDK compatibility is based on the installed game's versions or configured ranges. Only packages with cooked content require a matching host platform, architecture, cook platform, UE patch version and content backend. Keep unencrypted cooked content inside its own package root. Root or path collisions fail admission.

For one explicit load, pass a game-owned path and policy to this code on the Game Thread. For a dependency set, pass all paths to `LoadPackageSet` and inspect **every** result. Keep the policy consistent with startup. A default-constructed policy in code does not read the INI.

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

Use `GetStartupResults()` for startup diagnostics. Watchers can discover new packages. Active sessions pin the set and a new process may be necessary for replacements. See the [selection keys](Reference/Configuration.md), [approval rules](Security.md) and [load errors](Troubleshooting.md).

## World

### Integrate Mod startup and World readiness

1. The startup scan starts the default GameInstance Mod session when the selected packages and API host are ready. Games that choose their package set or grants explicitly set `bPrepareWorldAtStartup=False` and call `UModAPIHostSubsystem::StartExtensionSession` with their selection before preparing the first World. A persistent Mod instance receives load completion once per session.
2. Register live World providers, startup content slots and required Patch anchors on the Game Thread. The default standalone path calls `UModExtensionSubsystem::Prepare` from the World subsystem's `OnWorldBeginPlay`, before GameMode starts the actors. For explicit World policy, call `Prepare` before the first affected gameplay call. Check `IsReady` before calling `Super::StartPlay` in a game that requires the plan to start. Use `SetFailureHandler` or `GetFailure` to report the error. In an actor's C++ `BeginPlay`, invoke initialization Hooks that bind the actor after `Super::BeginPlay()` returns.
3. For multiplayer, wire the handshake into connection admission. Check release and contract identities on login and require the client's ready-plan acknowledgment before Join. For saves, check the release and required Mods before applying World effects, and supply migrations for Mod data and persistent references.
4. During shutdown, call `Stop` to stop admission and drain callbacks, and clear game-owned references. GameInstance Mod state survives travel. Reacquire World bindings in the destination World. Call `EndExtensionSession` after all Worlds have drained. The environment releases the instances before releasing the package leases.

### Providers and permissions

A callback can use its bound source. To offer a separate World provider call `UModAPIHostSubsystem::RegisterWorldProvider(TypeId, Instance)` with a live object of the exported type. Check `IsSuccess()`, retain the returned `FRegistration` and keep the object alive. The API host and extension subsystem have reflection paths `/Script/ModEnv.ModAPIHostSubsystem` and `/Script/ModEnv.ModExtensionSubsystem`.

To offer object operations, populate `FWorldPolicy::NativeObjects` before `Prepare`. Give each alias its exact exported World `TypeId` and a permission ID for use with a custom grant policy. A weak `Object` enables lookup from both the WASM SDK and the reflected behavior's typed Find node. A specific `FSoftClassPath` enables class loading, including an approved Blueprint class. Set `bCreate` to authorize plain UObject construction and `bRetain` to authorize strong leases. `bReadOnly` controls whether an alias permits mutation through exported APIs. Use is checked against the registered projection, current World and any configured grant restrictions.

For an exported local-player provider, add a `NativePlayers` alias with its exact type, the selected local player and a permission ID. The SDK's `FGamePlayer` uses the existing player scope and provider registry. A player or controller change revokes the old context.

An empty `FLoadPolicy::Grants` map allows the published capabilities. A populated map restricts missing Mod IDs to an empty set at load time. For session overrides use explicit entries per Mod. Read [grant precedence](Security.md) before enabling third-party packages.

### Content, Patches and services

1. **Content** — Before `Prepare`, configure `Mod::Extension::FContentSlot` with an asset class, any base entries and allowed actions. Register it with `DefineContentSlot`. For the SDK guide's `Badges` example, accept `UTexture2D` and enable provide. After readiness call `ResolveContent(TEXT("Badges"), TEXT("HighScore"))` where the UI chooses its image. Check `Status` for `Available`, `Disabled` or `Missing` before using `Path`. Hold a UE reference while displaying it. `Candidates` and `bUsedFallback` explain the decision.
2. **Patch** — Register an anchor with `RegisterAnchor`, its level, transform, permission and allowed effects. Limit spawned Actors, component attachments and data registrations to approved use. Read registered data with `ResolvePatchData`. Remove the anchor with its level. Actor and component effects require authority.
3. **Service** — Publish a supported service type. The provider declares the offer and registers it during **On Mod Register** or backs it with a Patch Actor. Consumers name a provider GUID and compatible version, then acquire the service during **On Mod Bind**. Reacquire on travel.

For example, the game can open an optional texture slot before World preparation. Check the return value and handle a rejected definition at that point.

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

Declare this slot once per World on the Game Thread. A required slot cannot use on-demand loading. The matching [author declaration](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#declare-and-bind-extensions) provides a new ID. A restricted Mod needs the `Content.Badges` grant. To replace a base entry, enable `bAllowReplace` and supply a default for that ID. Replacing a dependency's contribution additionally requires `bAllowReplaceProvided` and a required dependency on the provider.

Package only assets you may redistribute. For game content, expose a stable ID, slot or approved alias and cook the corresponding base assets with the game. SDK generation transfers the public contract. It does not export a copy of every game asset. Mod assets come from the author project and mount under `/Mod_<guid>/`.

## Persistence and multiplayer

Use `Mod::Extension::FModExtensionSave` for the game's snapshot boundary. Capture on a ready World, write a new file with `WriteNewFile` and keep the previous slot. Read with `ReadFile`, identify missing dependencies via `GetMissingMods` and select packages before preparing the next World. Use `FWorldPolicy::ValidatePreparation` to admit the save and `StageSavedState` to migrate a copy before effects. `FModSavePolicy` supplies block versions, per-step migrations, reference validation and exceptions for older releases. Preserve optional blocks. Reject missing required data. A WASM field archive alone does not write a game save.

For network play, prepare explicitly. Integrate `Mod::Extension::FModNetworkHandshake` on the Game Thread.

1. Attach `MakeLoginOption` to the client's login. The ready server calls `VerifyLogin` and `SendPlan` before Welcome.
2. On the pending connection call `ReceivePlan`, check errors, then use `GetExpectedPlan` for this peer and map. Feed the digest to `FWorldPolicy::ExpectedGameplayDigest`.
3. After readiness call `ConfirmPlan`. Gate Join on a recognized acknowledgment with `bAccepted` true from `ReceiveAcknowledgment`. `Reset` pending state on completion or failure. The game owns replication and reconnection.

## Optional distribution extension

Copy `ModExtensions_Distribution/` from the same release or development `Dist/` directory into the game's `Plugins/ModExtensions_Distribution/` and enable `ModExtensions_Distribution`. The two plugins are siblings. Games that only load Mods can install the framework alone.

Example of a Steam provider in `Config/DefaultGameMod.ini`, assuming the service is available on the game's platform.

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

The extension registers Workshop when SteamShared and the Steamworks SDK are available. Without OnlineSubsystem, mod.io can still use sessions supplied by the game. Steam Workshop supports Win64, Linux and Mac clients. The host initializes Steam and dispatches callbacks. Other options include `Modio`, `Nexus`, HTTP and custom providers. Custom plugins depend on `ModExtensions_Distribution`, link `ModDistribution` and register a factory with `Mod::Distribution::RegisterProviderFactory`. Use `Auto` to reuse platform sessions or `Explicit` with `SetSession` or `SetSessionService` to supply the game's login. Keep user credentials out of the INI.

Link `ModManagement` for installation, profiles, `UModImportTask::ImportMod(ModPath)` and file picker bridges. Pass a readable path, an authorized Android content URI or a retained Apple picker reference. The extension refreshes the inventory after manual additions and removals and supplies the selected startup paths to the framework. Online publishing in the Editor uses `ModPublishing`.

## Release

1. Freeze the game identity and API contract. Generate the versioned bundle from matching host artifacts. Install the plugin in `Host/Plugins/<plugin>/` into the game and enable it. Rebuild and verify the final Game link including that runtime. Keep the author variant out of the game.
2. Package a Development or Shipping Game using the intended Pak or IoStore backend. Retain the original link receipt, staged project and `Releases/<version>/<cook platform>/AssetRegistry.bin`. Align the release directory version with the game's project version.
3. Use [ModTool release publication](Reference/Tools.md) to emit the release metadata and a separate SDK. Ship the metadata with the game. Supply authors with the matching Editor and target details, permissions, installation policy and a way to trigger each example.

Mobile games target ARM64 devices. Run the SDK release tool on the staged game project before packaging the APK or IPA. Include the version file it writes under `Content` in the packaged game.

- Android uses the link receipt for the original ARM64 `.so` and the filename `ModRuntimeRelease.json`.
- iOS and iPadOS use the link receipt from the Mac that links the device executable and the filename `modruntimerelease.json`.

Pure WASM has no cook target. For assets including Blueprints, cook one archive per target and obtain separate approval for each archive digest. See the [target matrix](Compatibility.md).

## Check the end-to-end release

1. Copy the SDK plugin into a dedicated Mod project's `Plugins/` directory. Open the project in the matching Editor and create an asset or map under `Content/`.
2. To test an Event, create a concrete Blueprint derived from **Mod Instance** in the project content. In **On Mod Register**, use **Register Mod Extension** with an ID from the game SDK and a matching observer. Save `Extensions.json` at the project root with `{"schemaVersion":3,"contracts":[{"id":"<published-event-id>"}]}` and the actual ID. The SDK reads the declaration and fills in the signature. Publish the Event in the game and confirm that the Mod receives it.
3. Click **打包Mod** in the editor toolbar. For a project with assets, select one target and check the platform and architecture suffix on the result in `Saved/PackagedMods/`. WASM-only packages skip cooking and have no target suffix. Use `Saved/ModPackaging/<task>/Editor.log` and `Result.json` to diagnose failures.
4. Install the finished file into the matching staged game. Verify admission, asset discovery and loading, materials, World behavior, an unauthorized or incompatible case and shutdown. Qualify WASM and Blueprint calls, multiplayer and saves separately when used. Record the exact engine, architecture, configuration, content backend and renderer for the verified release. Link, Cook and archive checks cover their respective stages.

The SDK ships a separate guide for authors who need the full manifest and callback workflow. [Mod author guide](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md)
