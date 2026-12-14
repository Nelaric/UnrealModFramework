<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](GameDeveloperGuide.zh-CN.md)

# Game developer guide

Enable ModFramework, expose gameplay capabilities, build a game SDK and publish a matching game release and Mod authoring SDK. UnrealModFramework targets UE 5.6.1 and later. Use the UE installation, platform SDK and toolchain for the game build. Build the authoring SDK for the Editor platform, architecture and BuildId its recipients use.

## Install ModFramework

Obtain the distribution for the build computer's operating system and architecture. To export it from the framework checkout, run these commands from its root.

| Build host | C++20 toolchain | Build ModTool | Export distribution |
| --- | --- | --- | --- |
| Windows x64 | MSVC and Windows SDK | `.\UnrealPlugins\ModFramework\Tools\Build.bat` | `.\Scripts\GetDevelopmentPlugin.bat` |
| Linux x64 | GNU C++ | `sh UnrealPlugins/ModFramework/Tools/Build.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |
| macOS x64 / ARM64 | AppleClang from Xcode or Command Line Tools | `sh UnrealPlugins/ModFramework/Tools/Build.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |

The build script uses the bundled CMake 4.4.5 CLI and the host C++20 toolchain to build `UnrealPlugins/ModFramework/Tools/build/ModTool/`. UHT reads libclang 21.1.8 and its shared resource headers directly from `UnrealPlugins/ModFramework/Tools/ThirdParty/libclang/`. Both dependencies are available offline. The export command writes the plugin to `UnrealPlugins/ModFramework/Intermediate/Dist/ModFramework/` and includes only the host packages for CMake and libclang. The game target can differ from the build host.

Copy the distribution to `<game>/Plugins/ModFramework/` and enable `ModFramework` in the UE C++ project's plugin settings or `.uproject`. Follow the [host build workflow](#build-the-host) before opening the Editor. The installed plugin includes native tools under `Tools/build/<tool>/`.

The plugin ships with the [Wasmtime 48.0.11 headers and static libraries](../UnrealPlugins/ModFramework/ThirdParty/Wasmtime/README.md) for Windows and Linux x64, macOS x64 and ARM64, Android ARM64, and iOS/iPadOS ARM64 devices. A normal build uses the bundled package for its target without a separate Wasmtime download or compilation.

The authoring SDK compiles C++ to standard wasm32. Windows, macOS, Linux, iOS and Android games all use Wasmtime's `pulley64` target. Custom Wasmtime builds must include Cranelift to translate WASM into interpreter bytecode and Pulley to execute it. The host needs no native JIT for Mods.

## Optional distribution extension

Copy `Dist/ModExtensions_Distribution/` from the same export into the game's `Plugins/ModExtensions_Distribution/` and enable `ModExtensions_Distribution`. The two plugins are siblings. Games that only load Mods can install the framework alone.

When upgrading, replace the old plugin name `ModRuntime` with `ModFramework` in project and plugin descriptors, regenerate the host SDK and move old installations out of the plugin search path. Replace references to the individual `ModDistributionSteam`, `ModDistributionModio` and `ModDistributionNexus` plugins with `ModExtensions_Distribution`. Their module names are unchanged. Move any existing `ModCookTargets` array from `[ModDistribution]` to `[ModSDK]`. When disabling the extension in a game that disallows manual placement, set `bLoadAtStartup=False` under `[ModLoader]` or supply a game-owned startup source.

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

## Configure Mods for the game

In the game project's Level Editor toolbar, click the **Mod logo** to the right of the PIE controls. Choose **Mod 相关设置** to open **Project Settings → Plugins → Mod Framework**, or **问题反馈** to open [GitHub Issues](https://github.com/Nelaric/UnrealModFramework/issues).

Both pages save changes to `Config/DefaultGameMod.ini`. With the extension enabled, open **Project Settings → Plugins → Mod Distribution**, add an instance name under **启用的分发平台** and expand **平台实例设置** to configure it. Removing the name leaves its configuration section intact.

When upgrading, move `[ModLoader]`, `[ModDistribution]`, `[ModDistribution.Provider.<instance>]` and `[ModManagement]` from `DefaultGame.ini` into this file, preserving array operators. Leave `[ModExportMetadata]` in place. Convert the three fields from `Config/ModSDK.json` to a `[ModSDK]` section in the same file. The framework no longer reads Mod settings from the old locations.

~~~ini
[ModSDK]
PluginName=ExampleModSDK
SDKVersion=1.0.0
NativeNamespace=Example
~~~

All three fields are optional. The tools infer the plugin name and native C++ namespace. The SDK version defaults to `0.0.0` and must have three numeric components when specified. Rebuild the host targets and regenerate the SDK after changing these settings. Keep the UE project ID, project version and packaging settings in their standard engine locations.

## Expose capabilities and connect gameplay

Set project-specific choices in the `[ModExportMetadata]` section of `Config/DefaultGameMod.ini`. For example, `+APIPermissions=ScoreWrite` adds a permission choice. Publish stable IDs, permissions and supported signatures for the capabilities the game will expose. The C++ export markers are in `ExportMetadata`. Declare UE module dependencies for the interfaces your game uses.

| Game interface | Module dependency |
| --- | --- |
| `UModAPIHostSubsystem`, `UModExtensionSubsystem`, hooks, events, services, saves and network handshakes | `ModEnv` |
| Game API registry, exported types, object bindings and permissions | `ModAPI` |
| `IModLoaderModule` and archive mounting | `ModLoader` |

The C++ names `UModAPIHostSubsystem` and `UModExtensionSubsystem` are unchanged. Their reflection paths are `/Script/ModEnv.ModAPIHostSubsystem` and `/Script/ModEnv.ModExtensionSubsystem`. Modules calling `ExportMetadata.ConfigureExportModule` receive the `ModEnv` dependency automatically. The game does not need to initialize Wasmtime or either executor directly.

| Export | C++ declaration | Connection |
| --- | --- | --- |
| API | Include `ModExportMacros.h` and mark a public member with `MOD_EXPORT_API`. | Register the live provider. Calls run synchronously on the game thread. Define business results in the API signature. |
| Hook | Mark an instance member with `MOD_EXPORT_HOOK()`. Define it inside the class, inline in a header, or in a `.cpp` file. | Call it in the real gameplay path. `NoPre`, `NoOn` and `NoPost` disable individual stages. Disabling all three keeps the original operation and omits the Hook from the SDK. |
| Event | Mark the publisher with `MOD_EXPORT_EVENT` on a supported World type. Use `HostEndpoint` to name its endpoint when needed. | Call the publisher when the fact occurs. Select immediate delivery or delivery on a World tick. |

For example, declare this member in the public section of a reflected Actor with a World identity. Define `ChangeScore` in its `.cpp` to update and return the score, then call it from gameplay.

~~~cpp
MOD_EXPORT_HOOK()
int32 ChangeScore(int32 Delta);
~~~

Blueprint exports are collected from the project and its enabled project or external plugins. Open **蓝图Mod导出**, create the independent declaration, and set scope, signature and permissions. Implement an API in its implementation graph. Connect **Hook Point** or **Publish Event** in the gameplay graph, and supply original behavior for a Hook. Compile and save the assets. Only connected Hook and Event declarations from saved assets are exported. Preserve published identities when moving or renaming assets. Blueprint instance APIs accept scalar inputs and scalar or void results. Use the generated SDK's supported payload and operation combinations.

### Integrate Mod startup and World readiness

1. The startup scan starts the default GameInstance Mod session when the selected packages and API host are ready. Games that choose their package set or grants explicitly set `bPrepareWorldAtStartup=False` and call `UModAPIHostSubsystem::StartExtensionSession` with their selection before preparing the first World. A persistent Mod instance receives load completion once per session.
2. Register live World providers, startup content slots and required Patch anchors on the Game Thread. The default standalone path calls `UModExtensionSubsystem::Prepare` from the World subsystem's `OnWorldBeginPlay`, before GameMode starts the actors. For explicit World policy, call `Prepare` before the first affected gameplay call. Check `IsReady` before calling `Super::StartPlay` in a game that requires the plan to start. Use `SetFailureHandler` or `GetFailure` to report the error. In an actor's C++ `BeginPlay`, invoke initialization Hooks that bind the actor after `Super::BeginPlay()` returns.
3. For multiplayer, wire the handshake into connection admission. Check release and contract identities on login and require the client's ready-plan acknowledgment before Join. For saves, check the release and required Mods before applying World effects, and supply migrations for Mod data and persistent references.
4. During shutdown, call `Stop` to stop admission and drain callbacks, and clear game-owned references. GameInstance Mod state survives travel. Reacquire World bindings in the destination World. Call `EndExtensionSession` after all Worlds have drained. The environment releases the instances before releasing the package leases.

For C++20 authors targeting WASM, export the gameplay methods, Hook stages and Events on the source type. MDT groups those declarations into the corresponding SDK behavior class. For an actor named `AExampleCharacter`, the author includes `ExampleCharacter.h` and derives from `UExampleCharacter`. Game-side export names and signatures determine the behavior methods the author sees. `FString` value and const-reference inputs are passed as bounded UTF-8. Calls from Hook and Event overrides use the same published API contract as other calls.

To offer object operations, populate `FWorldPolicy::NativeObjects` before `Prepare`. Give each alias its exact exported World `TypeId` and a permission ID for use with a custom grant policy. A weak `Object` enables lookup from both the WASM SDK and the reflected behavior's typed Find node. A specific `FSoftClassPath` enables class loading, including an approved Blueprint class. Set `bCreate` to authorize plain UObject construction and `bRetain` to authorize strong leases. `bReadOnly` controls whether an alias permits mutation through exported APIs. Use is checked against the registered projection, current World and any configured grant restrictions.

For an exported local-player provider, add a `NativePlayers` alias with its exact type, the selected local player and a permission ID. The SDK's `FGamePlayer` uses the existing player scope and provider registry. A player or controller change revokes the old context.

After the World plan and service bindings succeed, the host delivers `OnModWorldReady` to lifecycle implementations that declare it. Keep game access behind exported functions. Only pass the objects, aliases and values required by the operation. Object properties have no direct projection. Reacquire handles on World or player change.

Use one direct SDK parent for each registered extension class. A single Mod can supply two WASM and two Blueprint implementations of the same SDK parent. Each class has a separate instance and must register its own callbacks. One Event reaches all matching subscriptions. The game orders both languages together. In every wrapping On callback, continue the chain exactly once. Never replay an operation after a downstream commit.

The API reference lists available integration entry points and signatures. [API reference](API/README.md)

### Publish Blueprint behavior parents

MDT generates reflected `UModBehavior` descendants in `GameExport` from the same explicit export contract used by the C++ SDK. Publish the matching author SDK and install its host variant in the game release. A public projection named `BP_ThirdPersonCharacter` appears as **BP_ThirdPersonCharacter Mod Behavior** in the Blueprint parent picker and as `UBP_ThirdPersonCharacterModBehavior` in C++. Its inherited overrides run on compatible existing game characters. Cook the Mod's Blueprints with the matching author SDK before packaging them. [Mod author guide](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#create-a-mod-behavior-blueprint)

## Build the host

Add this line at the end of the `.Build.cs` constructor for each module that declares C++ exports.

~~~csharp
ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
~~~

Build the Editor or Game target from the IDE or with the stock UE build scripts. UBT supplies the registered project and plugin modules for the current target. The framework generates their bindings and stages compiler inputs under `Intermediate/ModTools/Sources`, including `.cpp` files beside each module's `.Build.cs`.

Mobile games target ARM64 devices. Run the SDK release tool on the staged game project before packaging the APK or IPA. Include the version file it writes under `Content` in the packaged game.

- Android uses the link receipt for the original ARM64 `.so` and the filename `ModRuntimeRelease.json`.
- iOS and iPadOS use the link receipt from the Mac that links the device executable and the filename `modruntimerelease.json`.

C++ automatic Hooks accept non-`const` instance members with any number of SDK-encodable parameters and a `void` or SDK-encodable result. An unsupported type produces a diagnostic at the declaration that identifies the function and its parameter or return type.

UHT runs `ModTool header generate --request GenerationRequest.json` to validate active C++ and saved Blueprint exports and prepare the C++ Hook sources. Fix diagnostics at the indicated source location. The distribution locates ModTool and libclang automatically. Set `UMF_MOD_TOOL_EXECUTABLE` to use a local ModTool build. Specify a matching library and resource directory with `UMF_MHT_LIBCLANG` and `UMF_MHT_CLANG_RESOURCE_DIR` when replacing libclang.

For lexical diagnostics on declarations and options, run `ModTool header scan --project Game.uproject --metadata-options MetadataOptions.json`. The matching Editor's commandlet below writes the options to `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json` by default. The host build consumes the generated artifact manifest.

~~~text
UnrealEditor-Cmd "<game.uproject>" -run=ModExportOptions -unattended
~~~

## Generate the author SDK

1. In the game project's Level Editor toolbar, click the **Mod logo** to the right of the PIE controls and choose **生成 Mod SDK** and wait for the completion notification. The Editor saves the project and calls one `ModTool sdk build-author-sdk` command, which uses the open project's source, assets, and plugins. The notification opens the copy-ready plugin in `Saved/ModTools/DevelopmentSDK/<platform>/<plugin>`.
2. Copy the plugin into the standalone Mod project's `Plugins/` directory. Open the Mod project and click **打包 Mod** in the toolbar. Find the result in `Saved/PackagedMods/`.

A WASM-only build skips platform selection and cooking. The same `<project>-<version>.mod` works on all six targets with compatible game and SDK versions.

For Blueprints or other UE assets, choose one target per build. The Editor lists targets available through local UE platform support and SDKs, with the Editor's own target selected when available. Cook iOS and iPadOS assets on a Mac.

| Game target | Request `cookTarget` | UE cook platform |
| --- | --- | --- |
| Windows PC | `Win64/x64` | Windows |
| Linux PC | `Linux/x64` | Linux |
| Android | `Android/arm64` | Android_ASTC |
| iOS / iPadOS | `IOS/arm64` | IOS |
| macOS Intel | `Mac/x64` | Mac |
| macOS Apple Silicon | `Mac/arm64` | Mac |

For example, publish `Example-1.0.0-Win64-x64.mod` and `Example-1.0.0-Android-arm64.mod` for the same release. Distribute the file matching each game target. A platform or architecture mismatch rejects the entire package, including its program. Use the SHA-256 of the corresponding file for each target when pinning archives.

The SDK compiles the packaging code and exported signatures into the Editor module. Cooking uses the Mod project's assets and a temporary workspace. The plugin contains the game's public Unreal and C++ SDK authoring interfaces.

## Install and admit packages

With the extension enabled, `ModManagement` maintains the installation inventory and active profile and gives the selected paths and versions to `ModLoader`. `ModEnv` pins that selection and activates the executors for the GameInstance. Use the 32 lowercase digits of the author project's `[Mod] Guid` as the Mod ID. Select a release with `+PinnedVersions=<ModId>=<version>`. Packages with UE assets still require approval of the platform file's SHA-256.

The `.mod` archive lists each implementation by class ID, direct SDK parent, scope, executor, entry and callbacks. Supply WASM, cooked Blueprint behaviors or both. The host validates the cook target, archive, gameplay contracts and grants. Failure to prepare a required implementation rejects the plan for the whole package.

The game developer chooses where players can download or import Mods, which Mods to enable and when to load them. Complete the download on the game side, then call `Mod::Loader::IModLoaderModule::Get().LoadPackage(Input, Policy)` on the Game Thread. Choose one input per load. Downloads can run in the background. The load call is synchronous.

| Input | Usage |
| --- | --- |
| `const FString&` | Pass the path to a local `.mod` file the game can read. |
| `TConstArrayView<uint8>` | Pass the complete archive. Keep the bytes alive and unchanged until the call returns. |
| `FArchive&` | The loader reads from the current `Tell()` position to `TotalSize()`. Give it exclusive access to a readable, seekable stream during the call. If it cannot restore the original position, mounting fails. |

All three inputs use the same `FLoadPolicy`. Game and SDK compatibility is based on the installed game's versions or configured ranges. Only packages with cooked content require a matching host platform, architecture, UE build and content backend. Keep unencrypted cooked content inside its own package root. Root or path collisions fail admission.

Games can also discover local files in the default directories. For explicit loading only, set `bLoadAtStartup=False` in the game's `[ModLoader]` section.

| Host | Directory for top-level `.mod` files |
| --- | --- |
| Windows and Linux | `Mods/` beside the actual game executable |
| macOS | `~/Library/Application Support/Epic/<project>/Mods/` |
| iOS and Android | The game's writable `FPaths::ProjectSavedDir() / TEXT("Mods")` |
| Windows PIE | `<project>/Binaries/Win64/Mods/` |

For Windows PIE, enable **Allow Cooked Content in the Editor**. Start IoStore Editor runs with `-UsePaks -UseIoStore`. To load unversioned cooked assets, set `s.AllowUnversionedContentInEditor=1` in `[ConsoleVariables]` in `Config/DefaultEngine.ini`.

The GameInstance load callback can initialize Mod state. The World plan binds the available Hooks, Events, APIs, content slots, Patch anchors and services. The host checks signatures, stages and permitted operations. Supply per-Mod grants through `FLoadPolicy::Grants` when loading a package or through `StartExtensionSession` when selecting the session. Explicit first-World preparation also accepts `FWorldPolicy::Grants` when it opens the session. An empty set restricts a Mod to operations that require no grant.

Use the `[ModLoader]` section of `Config/DefaultGameMod.ini` to customize package discovery, admission or network compatibility.

| Intent | Setting |
| --- | --- |
| Disable startup discovery or directory watching | `bLoadAtStartup=False` or `bWatchForChanges=False`. |
| Choose a set and require specific Mods | `+EnabledMods=<ModId>` and `+RequiredMods=<ModId>`. Set `bEnableAllMods=False` with an empty enable list to select no Mods. |
| Pin an exact archive | `+PinnedArchives=<ModId>=<archive SHA-256>`. |
| Configure the archive allowlist | Add one `+TrustedPackageSha256=<digest>` per approved archive using `sha256` from its build result. A populated list enables enforcement for all packages by default. With `bEnforcePackageAllowlist=True`, an empty list rejects every package. When enforcement is active, even pinned archives must appear on the list. |
| Require approval only for cooked content | Set `bEnforcePackageAllowlist=False` to let WASM-only packages load without an allowlist entry. Packages with cooked assets, including Blueprint and mixed packages, still need a digest in `TrustedPackageSha256` or an exact `PinnedArchives` match for that Mod. Otherwise the loader returns `Untrusted` before mounting the content. |
| Admit compatible targets with different registries or approved equivalent archives | Set `NetworkBaseCompatibilitySha256` to the approved common digest on each compatible target. For approved equivalent Mod releases, use `+GameplayReleases=<archive SHA-256>=<ReleaseId>=<compatibility SHA-256>`. |

Rebuild legacy native Mods with the matching SDK. Replace nested Mod extension inheritance with direct SDK subclasses and cook affected Blueprints again. The host no longer opens third-party native libraries or exposes the v0 reflection entry. Retain admission controls for cooked content. Blueprint execution in UE still requires separate consideration of engine libraries, asset loading and resource usage.

Host code can call `IModLoaderModule::LoadPackage` or `LoadDirectory` before gameplay on the Game Thread and handle the completion result. A watched directory can discover new packages. Use a fresh process when testing a replacement revision.

## Check the end-to-end release

1. Copy the SDK plugin into a dedicated Mod project's `Plugins/` directory. Open the project in the matching Editor and create an asset or map under `Content/`.
2. To test an Event, create a concrete Blueprint derived from **Mod Instance** in the project content. In **On Mod Register**, use **Register Mod Extension** with an ID from the game SDK and a matching observer. Save `Extensions.json` at the project root with `{"schemaVersion":3,"contracts":[{"id":"<published-event-id>"}]}` and the actual ID. The SDK reads the declaration and fills in the signature. Publish the Event in the game and confirm that the Mod receives it.
3. Click **打包 Mod** in the editor toolbar. For a project with assets, select one target and check the platform and architecture suffix on the result in `Saved/PackagedMods/`. WASM-only packages skip cooking and have no target suffix. Use `Saved/ModPackaging/<task>/Editor.log` and `Result.json` to diagnose failures.
4. Install the finished file into the matching staged game. Verify admission, asset discovery and loading, materials, World behavior, an unauthorized or incompatible case and shutdown. Qualify WASM and Blueprint calls, multiplayer and saves separately when used. Record the exact engine, architecture, configuration, content backend and renderer for the verified release. Link, Cook and archive checks cover their respective stages.

The SDK ships a separate guide for authors who need the full manifest and callback workflow. [Mod author guide](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md)
