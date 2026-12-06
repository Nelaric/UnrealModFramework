<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](GameDeveloperGuide.zh-CN.md)

# Game developer guide

Enable ModRuntime, expose gameplay capabilities, build a game SDK and publish a matching game release and Mod authoring SDK. UnrealModFramework targets UE 5.6.1 and later. Use the UE installation, platform SDK and toolchain for the game build. Build the authoring SDK for the Editor platform, architecture and BuildId its recipients use.

## Install ModRuntime

Obtain the distribution for the build computer's operating system and architecture. To export it from the framework checkout, run these commands from its root.

| Build host | C++20 toolchain | Prepare tools | Export distribution |
| --- | --- | --- | --- |
| Windows | MSVC and Windows SDK | `.\Setup.bat` | `.\Scripts\GetDevelopmentPlugin.bat` |
| Linux | GNU C++ | `sh Setup.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |
| macOS | AppleClang from Xcode or Command Line Tools | `sh Setup.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |

Setup uses CMake 3.20 or later and prepares libclang and its matching resource headers. The initial dependency download requires network access. Release tool executables appear under `ModRuntime/Tools/build/<tool>/`. The export command writes the distributable plugin to `ModRuntime/Intermediate/Dist/ModRuntime/`.

Copy the distribution to `<game>/Plugins/ModRuntime/` and enable `ModRuntime` in the UE C++ project's plugin settings or `.uproject`. Follow the [host build workflow](#build-the-host) before opening the Editor. The installed plugin includes native tools under `Tools/build/<tool>/`.

## Expose capabilities and connect gameplay

By default, the framework discovers exports in project modules. To include enabled plugins by name or descriptor path, or to exclude modules, put `<project-name>.modexport` beside the `.uproject`.

~~~json
{
  "ExcludeModules": ["GameEditor"],
  "Plugins": ["Combat"]
}
~~~

Set project-specific choices in the `[ModExportMetadata]` section of `Config/DefaultGameMod.ini`. For example, `+APIPermissions=ScoreWrite` adds a permission choice. Publish stable IDs, permissions and supported signatures for the capabilities the game will expose. The C++ export markers are in `ExportMetadata`. Declare `ModAPI` or `ModLoader` dependencies in the game modules that directly use those subsystem or loader interfaces.

| Export | C++ declaration | Connection |
| --- | --- | --- |
| API | Include `ModExportMacros.h` and mark a public member with `MOD_EXPORT_API`. | Register the live provider. The generated profile uses synchronous Game Thread calls and `ReturnError`. |
| Hook | Mark an instance member with `MOD_EXPORT_HOOK()`. Define it inside the class, inline in a header, or in a `.cpp` file. | Call it in the real gameplay path. `NoPre`, `NoOn` and `NoPost` disable individual stages. Disabling all three keeps the original operation and omits the Hook from the SDK. |
| Event | Mark the publisher with `MOD_EXPORT_EVENT` on a supported World type. Use `HostEndpoint` to name its endpoint when needed. | Call the publisher when the fact occurs. Select immediate delivery or delivery on a World tick. |

For example, declare this member in the public section of a reflected Actor with a World identity. Define `ChangeScore` in its `.cpp` to update and return the score, then call it from gameplay.

~~~cpp
MOD_EXPORT_HOOK()
int32 ChangeScore(int32 Delta);
~~~

For Blueprint exports, open **蓝图Mod导出**, create the independent declaration, and set scope, signature and permissions. Implement an API in its implementation graph. Connect **Hook Point** or **Publish Event** in the gameplay graph, and supply original behavior for a Hook. Compile and save the assets. Only connected Hook and Event declarations from saved assets are exported. Preserve published identities when moving or renaming assets. Blueprint instance APIs accept scalar inputs and scalar or void results. Use the generated SDK's supported payload and operation combinations.

### Integrate World readiness and shutdown

1. On the Game Thread, use `UModAPIHostSubsystem::RegisterWorldProvider` to register each live World API provider. Retain the registration for its required lifetime.
2. Define content slots, Patch anchors and permissions on the World extension subsystem. Call `UModExtensionSubsystem::Prepare` with the game's World policy before opening gameplay. Check success and `IsReady` before admitting players. Use `SetFailureHandler` for a terminal World failure. Package admission and World readiness have separate results.
3. For multiplayer, wire the handshake into connection admission. Check release and contract identities on login and require the client's ready-plan acknowledgment before Join. For saves, check the release and required Mods before applying World effects, and supply migrations for Mod data and persistent references.
4. During shutdown, call `Stop` to stop admission and drain callbacks, and clear game-owned references. Reacquire bindings in a new World. To change the package selection, call `EndExtensionSession` after all Worlds have drained. Start a new process to replace a loaded native revision.

For native C++20 authors, export the gameplay methods, Hook stages and Events on the source type. MDT groups those declarations into the corresponding SDK behavior class. For an actor named `AExampleCharacter`, the author includes `ExampleCharacter.h` and derives from `UExampleCharacter`. Game-side export names and signatures determine the behavior methods the author sees. `FString` value and const-reference inputs are passed as bounded UTF-8. Ordinary API grants apply to calls made from Hook and Event overrides.

To offer object operations, populate `FWorldPolicy::NativeObjects` before `Prepare`. Give each alias its exact exported World `TypeId` and a permission included in the intended Mod's grants. A weak `Object` enables lookup from both the Native SDK and the reflected behavior's typed Find node. A specific `FSoftClassPath` enables class loading, including an approved Blueprint class. Set `bCreate` to authorize plain UObject construction and `bRetain` to authorize strong leases. `bReadOnly` controls whether an alias permits mutation through exported APIs. The registered projection, current World and activation grant are checked on use.

For an exported local-player provider, add a `NativePlayers` alias with its exact type, the selected local player and a grant. The SDK's `FGamePlayer` uses the existing player scope and provider registry. A player or controller change revokes the old context.

Native SDK lifecycle instances receive `OnModWorldReady` after the World plan and service bindings pass validation. `ReflectNativeMod` is a game-thread entry for inspecting the selected Mod's own objects through the V2 reflection buffer protocol. [Native API reference](API/README.md#native-sdk)

The API reference lists available integration entry points and signatures. [API reference](API/README.md)

### Publish Blueprint behavior parents

MDT generates reflected `UModBehavior` descendants in `GameExport` from the same explicit export contract used by Native SDK generation. Publish the matching author SDK and install its host variant in the game release. A public projection named `BP_ThirdPersonCharacter` appears as **BP_ThirdPersonCharacter Mod Behavior** in the Blueprint parent picker and as `UBP_ThirdPersonCharacterModBehavior` in C++. Its inherited overrides run on compatible existing game characters. The SDK's versioned reflection projection supplies redirects for earlier generated behavior names. Reopen and recook affected Blueprints with the matching SDK before packaging them. [Mod author guide](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#create-a-mod-behavior-blueprint)

## Build the host

Add this line at the end of the `.Build.cs` constructor for each module that declares C++ exports.

~~~csharp
ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
~~~

Build the Editor or Game target from the IDE or with the stock UE build scripts. During the UBT build, the plugin scans the exports, generates the bindings, and stages compiler inputs under the project's `Intermediate/ModTools/Sources` directory. This includes `.cpp` files beside the module's `.Build.cs`. If the registration is missing, the build diagnostic identifies the module, its rules file and the line to add.

C++ automatic Hooks accept non-`const` instance members with any number of SDK-encodable parameters and a `void` or SDK-encodable result. An unsupported type produces a diagnostic at the declaration that identifies the function and its parameter or return type.

UHT runs ModHeaderTool (MHT) to validate active C++ and saved Blueprint exports, and ModSourceTool (MST) to check source-level failures and prepare C++ Hook sources. Fix diagnostics at the specified declaration or return. The distribution locates both tools and libclang automatically. For a local replacement, set `UMF_MHT_EXECUTABLE` or `UMF_MOD_SOURCE_TOOL_EXECUTABLE`. Specify a matching library and resource directory with `UMF_MHT_LIBCLANG` and `UMF_MHT_CLANG_RESOURCE_DIR` when replacing libclang.

For discovery problems, run `ModHeaderTool discover <game.uproject>` to see selected modules and export markers. For declaration and option diagnostics, run `ModHeaderTool scan <game.uproject> <MetadataOptions.json>`. The matching Editor's commandlet below writes the options to `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json` by default. The host build consumes the generated artifact manifest.

~~~text
UnrealEditor-Cmd "<game.uproject>" -run=ModExportOptions -unattended
~~~

## Generate and verify the game SDK

1. In the matching game Editor, choose **Tools → 构建 Mod 开发 SDK** and save when prompted. A stale Editor may need an update and restart. Each build uses the same `Saved/ModTools/DevelopmentSDK/<platform>/<plugin-name>` directory. Open the completed plugin from the Editor notification and copy it to the author project's `Plugins` directory, or point a directory junction at the fixed plugin directory. Close any program holding a reported SDK file open before retrying a blocked rebuild. Author C++ modules use `GameExport` in their `.Build.cs` dependencies. Build records and task logs are in `Intermediate/ModTools/DevelopmentSDK`.
2. For a headless build that also verifies the Game linkage with the generated host SDK, supply the project and full UE Build Tools, including AutomationTool.

   ~~~text
   ModSDKTool build-development --engine <UE-installation> --project <game.uproject>
   ~~~

3. For explicitly versioned output, build the native Development Editor and the Game targets covered by the SDK, then run `plan` and `build` from beside the game's `.uproject`. To pin a released identity or choose a version, set `pluginName`, `sdkVersion` or `nativeNamespace` in `Config/ModSDK.json`. A plugin name or namespace starts with a letter and uses letters, digits or underscores, up to 80 characters. An SDK version has three integer components. Versioned bundles publish to `Intermediate/ModTools/ModSDKTool/<plugin-name>/<sdk-version>`. A published bundle is reused by plugin name and SDK version. To publish changed inputs, select a new version.

   ~~~text
   ModSDKTool plan
   ModSDKTool build
   ModSDKTool inspect --bundle <bundle-directory>
   ~~~

   The authoring plugin's **Tools → Mod SDK** menu can also plan or build for a selected game project. Use `inspect` with either bundle layout to read its publication identity and capabilities.
4. Use the bundle's `Host/Plugins/<game-sdk>/` variant for the game. Game release preparation installs it into the release build. In a clean author project with the matching Editor, enable both author plugins to use the exported types and extensions. Publish the local author SDK with the game release data to enable packaging.

To build the independently installable `ModDevelopmentSDKEditor` plugin for a particular Editor, run the following on its platform. Supply the matching .NET host, AutomationTool assembly, Editor module record, architecture and MBT. The output is the authoring plugin at the package path. Replacing it requires a filesystem that supports atomic directory publication. Deliver the separate game SDK alongside it.

~~~text
ModSDKTool build-editor --package <plugin-directory> --dotnet <dotnet> --automation-tool <AutomationTool.dll> --editor-modules <UnrealEditor.modules> --architecture <x64-or-arm64> --mbt <ModBuildTool>
~~~

## Prepare the base game releases

| Authoring Editor | Targets in the resulting `.mod` |
| --- | --- |
| Windows | Win64/x64, Win64/ARM64, Linux/x64 and LinuxArm64/ARM64 |
| macOS | Mac/x64 and Mac/ARM64 |

Prepare the four Windows/Linux releases on Windows and the two Mac releases on macOS. On the game build hosts, use Python 3.11 or newer, the matching framework tools and a UE build with the target Engine libraries, compilers and shader tools. Use the same base game version and SDK contract across a target set. Releases can use Development or Shipping and Pak or IoStore. A Mod with native extensions requires Pak for every target. [UE Linux toolchains](https://dev.epicgames.com/documentation/unreal-engine/linux-development-requirements-for-unreal-engine) · [UE macOS requirements](https://dev.epicgames.com/documentation/unreal-engine/macos-development-requirements-for-unreal-engine)

From the framework repository, use the verified versioned SDK bundle and matching game source. Start with a game project that does not already contain the generated host SDK. This example prepares the Windows/Linux release.

~~~json
{
  "project": "D:/Game/MyGame.uproject",
  "editorTarget": "MyGameEditor",
  "gameTarget": "MyGame",
  "engine": "D:/UE/Engine",
  "mdt": "D:/UMF/ModSDKTool.exe",
  "bundle": "D:/SDK/MyGameSDK",
  "configuration": "Shipping",
  "backend": "Pak",
  "release": "1.0.0",
  "targets": ["Win64-x64", "Win64-arm64", "Linux-x64", "LinuxArm64-arm64"]
}
~~~

~~~text
python ModRuntime/Packaging/Worker.py prepare game.json D:/Releases/1.0.0
~~~

For a Mac release, use `["Mac-x64", "Mac-arm64"]` and the matching Mac engine and SDK bundle. The command builds and cooks each game target and writes `Stage/`, `SDK/` and `Cook.json` under its target directory. Distribute the applicable `Stage/` with its `ModRuntimeRelease.json`. Pass the release root to SDK publication.

The installed game's `baseReleaseVersion` and `sdkVersion` are the exact versions accepted by default. To accept a range, set that field under `compatibility` in `game.json`. For instance, `"compatibility": {"sdkVersion": {"minimum": "2.0.0", "before": "3.0.0"}}` accepts SDK versions from 2.0.0 up to 3.0.0, excluding 3.0.0. Use three numeric components in range bounds and matching versions. The command writes the ranges to `ModRuntimeRelease.json`.

## Publish the local author SDK

Supply a distributable cook project with the same `.uproject` filename and Game target as the release. Include precompiled Editor modules for the SDK host, target rules used by UAT, the game's cook settings for unencrypted DLC and the base content exposed to Mod authors. This project is copied into the author SDK.

Prepare the `toolchains` directory for the authoring Editor.

- For Windows, unpack a Windows LLVM-MinGW UCRT release into `Windows/`, with `x86_64-w64-mingw32-clang++.exe` and `aarch64-w64-mingw32-clang++.exe` in `Windows/bin/`. Put the matching Windows-hosted UE Linux cross toolchain in `Linux/`, with `ToolchainVersion.txt` and both target sysroots directly inside it. Keep the distribution notices. The SDK selects these tools for the packaging job. [LLVM-MinGW releases](https://github.com/mstorsjo/llvm-mingw/releases)
- For macOS, add `Xcode.json` with the `url` of an authorized HTTPS download of the matching Apple-signed Xcode `.xip` and its lowercase SHA-256 in `sha256`. The SDK selects a compatible installed Xcode or expands the download into the user's Library cache. It prepares the Metal component as needed. Apple may require first-launch approval. [Xcode configuration](https://developer.apple.com/documentation/xcode/configuring-command-line-tools-settings) · [Apple Metal component](https://developer.apple.com/documentation/xcode/downloading-and-installing-additional-xcode-components)

Use this `sdk.json` on the game developer's machine.

~~~json
{
  "bundle": "D:/SDK/MyGameSDK",
  "releases": "D:/Releases/1.0.0",
  "cookProject": "D:/AuthoringCookProject/MyGame.uproject",
  "toolchains": "D:/AuthoringToolchains"
}
~~~

~~~text
python ModRuntime/Packaging/Worker.py publish sdk.json D:/SDK/Author
~~~

Distribute the resulting `Author/` for each supported Editor. Its two plugins include the cook project, base release data, native headers and SDK-managed tools. Authors install them in their authoring project and use the matching Editor to cook and package locally.

For locally built native libraries on macOS, configure the game to permit them under Apple library validation. A release configured with `macTeamId` requires the game's signing team for native libraries and supports local content packages. [Apple library validation](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.security.cs.disable-library-validation)

## Install and admit packages

A published `.mod` is a single UMFMOD v5 archive. Its logical manifest carries the Mod identity, version, package namespace, lifecycle and extension declarations. The index records each target's cooked payload, release identity and integrity digests. A target may also carry an independent native library. The extension declaration version is independent of the archive version.

The loader selects the payload for the exact host platform and architecture. Game and SDK compatibility is based on the installed game's versions or configured ranges. The selected payload must also use the host's UE build and cooked backend. Keep unencrypted cooked content inside its own package root. Root or path collisions fail admission.

| Host | Location of `ModRuntimeRelease.json` | Directory for top-level `.mod` files |
| --- | --- | --- |
| Windows and Linux | Beside the actual game executable | `Mods/` beside that executable |
| macOS | `Contents/Resources` in the signed app | `~/Library/Application Support/Epic/<project>/Mods/` |
| Windows PIE | `<project>/Binaries/Win64/` | `<project>/Binaries/Win64/Mods/` |

For Windows PIE, enable **Allow Cooked Content in the Editor**. Start IoStore Editor runs with `-UsePaks -UseIoStore`. To load unversioned cooked assets, set `s.AllowUnversionedContentInEditor=1` in `[ConsoleVariables]` in `Config/DefaultEngine.ini`.

Set the policy in the `[ModLoader]` section of `Config/DefaultGame.ini`.

| Intent | Setting |
| --- | --- |
| Disable startup discovery or directory watching | `bLoadAtStartup=False` or `bWatchForChanges=False`. |
| Choose a set and require specific Mods | `+EnabledMods=<ModId>` and `+RequiredMods=<ModId>`. Set `bEnableAllMods=False` with an empty enable list to select no Mods. |
| Pin an exact archive | `+PinnedArchives=<ModId>=<archive SHA-256>`. |
| Enforce an archive allowlist | Add one `+TrustedPackageSha256=<digest>` per approved archive using `sha256` from its build result. A populated list enables enforcement by default. `bEnforcePackageAllowlist=True` requires a match even for an empty list. `False` disables enforcement. |
| Grant a gameplay capability | `+ExtensionGrants=<ModId>=<permission ID>`. |
| Use native code on matching Pak releases | The SDK compiles against its C ABI headers and inspects each target library. Use the game's archive policy and gameplay grants for admission and extension access. Native libraries execute with the game's privileges. |
| Admit compatible targets with different registries or approved equivalent archives | Set `NetworkBaseCompatibilitySha256` to the approved common digest on each compatible target. For approved equivalent Mod releases, use `+GameplayReleases=<archive SHA-256>=<ReleaseId>=<compatibility SHA-256>`. |

Host code can call `IModLoaderModule::LoadPackage` or `LoadDirectory` before gameplay on the Game Thread and handle the completion result. A watched directory can discover new packages. Use a fresh process when testing a replacement revision.

## Check the end-to-end release

1. Install and enable both `Author/Plugins/` plugins in a clean author project using the matching local Editor and release SDK. Create and save a content-only project plugin with its own package root and a test asset or map.
2. To test an Event, create a concrete Blueprint derived from **Mod Instance** in the content plugin. In **On Mod Register**, use **Register Mod Extension** with an ID from the game SDK and a matching observer. Add a version 2 extension manifest containing `{"schemaVersion":2,"contracts":[{"id":"<published-event-id>"}]}` with the actual ID. The SDK fills in the signature. Grant the capability in the game and observe whether the test receives the Event.
3. Choose **Mod → 打包 Mod…**, select the plugin, enter a three-part version such as `1.0.0`, choose the manifest if used and start packaging. The SDK builds the complete target set locally. The completed file defaults to `Saved/PackagedMods/<name>-<version>.mod`. Use `Saved/ModPackaging/<task>/Editor.log` and `Result.json` to diagnose failures.
4. Install the finished file into the matching staged game. Verify admission, asset discovery and loading, materials, World behavior, an unauthorized or incompatible case and shutdown. Qualify native calls, multiplayer and saves separately when used. Record the exact engine, architecture, configuration, content backend and renderer for the verified release. Link, Cook and archive checks cover their respective stages.

The SDK ships a separate guide for authors who need the full manifest and native callback workflow. [Mod author guide](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md)
