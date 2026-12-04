<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](GameDeveloperGuide.zh-CN.md)

# Game developer guide

Enable ModRuntime, expose gameplay capabilities, build a game SDK and publish a matching game release and Mod author kit. UnrealModFramework targets UE 5.6.1 and later. Use the UE installation, platform SDK and toolchain for the game build. Build the author kit for the Editor platform, architecture and BuildId its recipients use.

## Install ModRuntime

Obtain the distribution for the build computer's operating system and architecture. To export it from the framework checkout, run these commands from its root.

| Build host | C++20 toolchain | Prepare tools | Export distribution |
| --- | --- | --- | --- |
| Windows | MSVC and Windows SDK | `.\Setup.bat` | `.\Scripts\GetDevelopmentPlugin.bat` |
| Linux | GNU C++ | `sh Setup.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |
| macOS | AppleClang from Xcode or Command Line Tools | `sh Setup.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |

Setup uses CMake 3.20 or later and prepares libclang and its matching resource headers. The initial dependency download requires network access. Release tool executables appear under `ModRuntime/Tools/build/<tool>/`. The export command writes the distributable plugin to `ModRuntime/Intermediate/Dist/ModRuntime/`.

Copy the distribution to `<game>/Plugins/ModRuntime/` and enable `ModRuntime` in the UE C++ project's plugin settings or `.uproject`. Build the Editor before opening it. For a project that already declares exports, use the [host build command](#build-the-host). In the installed plugin, the native tools are under `Tools/build/<tool>/`. Use their full paths or put those directories on `PATH` for the command examples below.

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
| Hook | Mark the member with `MOD_EXPORT_HOOK()` and define it out of line in its `.cpp`. | Call it in the real gameplay path. `NoPre`, `NoOn` and `NoPost` disable individual stages. Disabling all three keeps the original operation and omits the Hook from the SDK. |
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

The API reference lists available integration entry points and signatures. [API reference](API/README.md)

## Build the host

Use ModBuildTool (MBT) for an exporting Editor or Game target. Each call builds one platform, configuration and architecture with the matching full UE build environment and target SDK. Set `--engine` to the UE installation, `--project` to the `.uproject`, and `--target` to the game's UE target name.

~~~text
ModBuildTool build-project-host --engine "C:/UE_5.6/Engine" --project "D:/Game/MyGame.uproject" --target MyGameEditor --platform Win64 --configuration Development --architecture x64
ModBuildTool build-project-host --engine "C:/UE_5.6/Engine" --project "D:/Game/MyGame.uproject" --target MyGame --platform Win64 --configuration Development --architecture x64
~~~

Direct UBT, IDE or Live Coding builds may report that an exporting project needs MBT. Update the Editor before using new exports. MBT verifies generated host linkage on supported targets. The independent archive path accepts matching COFF, ELF or thin Mach-O compiler inputs for x64 and ARM64. It excludes LTO, precompiled headers, unity builds, C++ modules and header units.

UHT runs ModHeaderTool (MHT) to validate active C++ and saved Blueprint exports, and ModSourceTool (MST) to check source-level failures and prepare C++ Hook sources. Fix diagnostics at the specified declaration or return. The distribution locates both tools and libclang automatically. For a local replacement, set `UMF_MHT_EXECUTABLE` or `UMF_MOD_SOURCE_TOOL_EXECUTABLE`. Specify a matching library and resource directory with `UMF_MHT_LIBCLANG` and `UMF_MHT_CLANG_RESOURCE_DIR` when replacing libclang.

For discovery problems, run `ModHeaderTool discover <game.uproject>` to see selected modules and export markers. For declaration and option diagnostics, run `ModHeaderTool scan <game.uproject> <MetadataOptions.json>`. The matching Editor's commandlet below writes the options to `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json` by default. The host build consumes the generated artifact manifest.

~~~text
UnrealEditor-Cmd "<game.uproject>" -run=ModExportOptions -unattended
~~~

## Generate and verify the game SDK

1. In the matching game Editor, choose **Tools → 构建 Mod 开发插件** and save when prompted. A stale Editor may need an update and restart. Correct invalid or changed input and retry. The verified bundle appears under `Saved/ModTools/DevelopmentKit/<plugin-name>/<fingerprint>`.
2. For a headless build that also verifies the Game linkage with the generated host SDK, supply the project and full UE Build Tools, including AutomationTool.

   ~~~text
   ModSDKTool build-development --engine <UE-installation> --project <game.uproject>
   ~~~

3. For explicitly versioned output, build the native Development Editor and the Game targets covered by the SDK, then run `plan` and `build` from beside the game's `.uproject`. To pin a released identity or choose a version, set `pluginName`, `sdkVersion` or `nativeNamespace` in `Config/ModSDK.json`. A plugin name or namespace starts with a letter and uses letters, digits or underscores, up to 80 characters. An SDK version has three integer components. Versioned bundles publish to `Intermediate/ModTools/ModSDKTool/<plugin-name>/<sdk-version>`. Identical inputs can reuse a verified bundle. Changed inputs need a new version.

   ~~~text
   ModSDKTool plan
   ModSDKTool build
   ModSDKTool inspect --bundle <bundle-directory>
   ~~~

   The authoring plugin's **Tools → Mod SDK** menu can also plan or build for a selected game project. Use `inspect` with either bundle layout to validate it and report its identities and capabilities.
4. Use the bundle's `Host/Plugins/<game-sdk>/` variant for the game. Worker preparation installs it into its release build. In a clean author project with the matching Editor, copy both plugins from the bundle's `Plugins/` and enable them. Verify the exported types and extension IDs. The development kit supports editing. The publisher binds a build service when preparing the release kit.

To build the independently installable `ModDevelopmentSDKEditor` plugin for a particular Editor, run the following on its platform. Supply the matching .NET host, AutomationTool assembly, Editor module record, architecture and MBT. The output is the authoring plugin at the package path. Replacing it requires a filesystem that supports atomic directory publication. Deliver the separate game SDK alongside it.

~~~text
ModSDKTool build-editor --package <plugin-directory> --dotnet <dotnet> --automation-tool <AutomationTool.dll> --editor-modules <UnrealEditor.modules> --architecture <x64-or-arm64> --mbt <ModBuildTool>
~~~

## Choose the release targets and build environment

| UBT platform | Architectures | Cook platform | Target toolchain |
| --- | --- | --- | --- |
| Win64 | x64, arm64 | Windows | MSVC, Windows SDK and matching Engine libraries |
| Linux | x64 | Linux | UE-selected Linux toolchain and sysroot |
| LinuxArm64 | arm64 | LinuxArm64 | UE-selected ARM64 Linux toolchain and sysroot |
| Mac | x64, arm64 | Mac | Authorized Mac, Xcode, Metal and macOS SDK |

The default `all` package kind requires all six targets. `windows-linux` requires the first four, and `macos` requires both Mac targets. Node keys take the form `<UBT-platform>-<architecture>`. The matrix excludes ARM64EC and uses thin images per Mac architecture.

Each node needs Python 3.11 or later, OpenSSH, the matching framework tools and full matching UE with the target Engine libraries, UBT, AutomationTool, Turnkey and shader tools. Turnkey uses the node's authorized installation sources. Verify that the installation includes the Game architectures and tools. Keep UE and platform SDKs on authorized machines. [Unreal Engine EULA](https://www.unrealengine.com/eula/unreal) · [UE Linux toolchain requirements](https://dev.epicgames.com/documentation/unreal-engine/linux-development-requirements-for-unreal-engine) · [UE macOS requirements](https://dev.epicgames.com/documentation/unreal-engine/macos-development-requirements-for-unreal-engine)

Workers prepare `Development` or `Shipping` releases with `Pak` or `IoStore`. Independent native callbacks require Pak on all selected targets. Validate the exact combinations you publish in the game.

## Deploy and publish

Run the commands from the framework checkout's root or use absolute paths. Use `python3` if that is the installed interpreter.

### 1. Set the signing key

The signing host needs Python 3.11 or later, OpenSSH and OpenSSL 3. Generate an Ed25519 archive signing key. Keep the private key on the signing host and put the printed 64-character lowercase hexadecimal public key in each node configuration. Manage SSH host keys separately.

~~~sh
openssl genpkey -algorithm ED25519 -out build.pem
python ModRuntime/Packaging/Service.py public-key build.pem
~~~

### 2. Prepare all worker nodes

Use the verified SDK bundle and matching game source, starting with a copy that does not already contain the generated host SDK. Set absolute paths in `node.json`. This example prepares the Windows portion of a `windows-linux` release. Configure the two matching Linux target keys and toolchains on suitable nodes.

~~~json
{
  "project": "D:/Game/MyGame.uproject",
  "editorTarget": "MyGameEditor",
  "gameTarget": "MyGame",
  "engine": "D:/UE/Engine",
  "mbt": "D:/UMF/ModBuildTool.exe",
  "mdt": "D:/UMF/ModSDKTool.exe",
  "bundle": "D:/SDK/MyGameSDK",
  "configuration": "Shipping",
  "backend": "Pak",
  "release": "1.0",
  "buildPublicKey": "<64 lowercase hexadecimal characters>",
  "targets": ["Win64-x64", "Win64-arm64"]
}
~~~

~~~text
python ModRuntime/Packaging/Worker.py prepare node.json D:/Releases/1.0
~~~

The worker installs the host SDK, builds the game and cooks and stages the base release. It runs the game-side cook inspector and verifies the release association. Distribute the prepared Stage and retain its matching release data for Mod builds. Keep the Stage's `ModRuntimeRelease.json` with the game. It records the release identity and public signing key.

### 3. Bind the SSH endpoints

Use dedicated public-key accounts with a fixed interpreter and absolute script path in OpenSSH `ForceCommand`. Allow only the signing host to connect to workers. Bind the worker account to the first command and the author-facing signing service account to the second, substituting your directories.

~~~text
/usr/bin/python3 /srv/umf/ModRuntime/Packaging/Worker.py serve /srv/releases/1.0
/usr/bin/python3 /srv/umf/ModRuntime/Packaging/Service.py serve /srv/services/1.0
~~~

Disable interactive shells, port and agent forwarding, and user-controlled environment variables. Keep protocol stdout clear of diagnostics and pin each endpoint's Ed25519 SSH host key. Compilers and cook tools process submitted material. Run workers in isolated low-privilege environments without private keys or sensitive data. Limit network access, storage, concurrency and process lifetime. Restore or replace the worker environment after untrusted submissions. Keep signing credentials and writable signing installations inaccessible to workers.

### 4. Publish the service and deliver the author kit

Set the following fields in `service.json`.

| Field | Value |
| --- | --- |
| `bundle`, `mdt`, `key` | Absolute paths on the signing host to the verified SDK bundle, MDT and Ed25519 signing key. |
| `endpoint` | The author-facing service connection record. |
| `nodes` | Object mapping each target key in the package kind to its worker connection. Reuse a connection record when one worker serves multiple targets. |
| `packageKind` | `all` by default. Set `windows-linux` or `macos` for those target sets. |

Each connection record contains the endpoint's Ed25519 SSH host key in `hostKey`.

~~~json
{
  "host": "build.example.com",
  "port": 22,
  "user": "modbuild",
  "hostKey": "ssh-ed25519 <base64>"
}
~~~

For native Mac releases requiring same-Team-ID library validation, set `macTeamId` on the corresponding nodes. Run the signing service on a Mac and configure `mbt` and `macSigning`. The latter contains `team`, the 40-hex signing certificate fingerprint `identity`, and the absolute `approvals` JSON path. Map source snapshot SHA-256 digests to target names and approved ad hoc image SHA-256 digests in that file. Sign and notarize the staged app using the game's release process. [Apple library validation](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.security.cs.disable-library-validation)

Publish to a fresh service directory. Publication checks the release, SDK and signing identity on all required nodes.

~~~text
python ModRuntime/Packaging/Service.py publish service.json <service-release-directory>
~~~

Distribute only `Author/`, which contains both Editor plugins, native headers and the service binding. Keep the catalog, node data and signing keys private. For signing-key rotation, prepare and publish a matching game and service release.

## Install and admit packages

A published `.mod` is a single Ed25519-signed UMFMOD v5 archive. Its logical manifest carries the Mod identity, version, package namespace, lifecycle and extension declarations. The signed index binds each target's cooked payload, registry data, shader artifacts and optional native library to the game release and integrity digests. The extension declaration version is independent of the archive version.

The loader verifies signatures, payload integrity and an exact host platform and architecture. The host must match the game release, UE build, SDK contract, base registry and Cook profile. Older archive formats and a missing exact host payload are incompatible. Keep unencrypted cooked content inside its own package root. Root or path collisions fail admission.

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
| Permit approved native code on matching Pak releases | `bAllowNativeExtensions=True`. Approve source, archive and gameplay grants separately. Native libraries execute with the game's privileges. The build service uses the SDK C ABI and checks target images and approved system imports. |
| Admit compatible targets with different registries or approved equivalent archives | Set `NetworkBaseCompatibilitySha256` to the approved common digest on each compatible target. For approved equivalent Mod releases, use `+GameplayReleases=<archive SHA-256>=<ReleaseId>=<compatibility SHA-256>`. |

Host code can call `IModLoaderModule::LoadPackage` or `LoadDirectory` before gameplay on the Game Thread and handle the completion result. A watched directory can discover new packages. Use a fresh process when testing a replacement revision.

## Check the end-to-end release

1. Install and enable both `Author/Plugins/` plugins in a clean author project using the matching Editor. Set up the publisher-authorized SSH identity and system OpenSSH. The editor uses UE's bundled Python 3.11. Create and save a content-only project plugin with its own package root and a test asset or map.
2. To test an Event, create a concrete Blueprint derived from **Mod Instance** in the content plugin. In **On Mod Register**, use **Register Mod Extension** with an ID from the game SDK and a matching observer. Add a version 2 extension manifest containing `{"schemaVersion":2,"contracts":[{"id":"<published-event-id>"}]}` with the actual ID. The SDK fills in the signature. Grant the capability in the game and observe whether the test receives the Event.
3. Choose **Mod → 打包 Mod…**, select the plugin, enter a three-part version such as `1.0.0`, choose the manifest if used and start packaging. All targets in the kit must pass. The completed file defaults to `Saved/PackagedMods/<name>-<version>.mod`. Use `Saved/ModPackaging/<task>/Editor.log` and `Result.json` to diagnose failures. The service requires network access and has no public enrollment or job scheduler. A client's cancellation can leave the worker running temporarily.
4. Install the finished file into the matching staged game. Verify admission, asset discovery and loading, materials, World behavior, an unauthorized or incompatible case and shutdown. Qualify native calls, multiplayer and saves separately when used. Record the exact engine, architecture, configuration, content backend and renderer for the verified release. Link, Cook and archive checks cover their respective stages.

The kit ships a separate guide for authors who need the full manifest and native callback workflow. [Mod author guide](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md)
