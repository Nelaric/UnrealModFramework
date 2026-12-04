<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](GameIntegration.zh-CN.md)

# Game integration

## Install and configure ModRuntime

1. Obtain the ModRuntime distribution for the operating system and architecture of the build computer. To export it from a development checkout, complete [tool setup](DevelopmentWorkflow.md#tool-setup), then run `.\Scripts\GetDevelopmentPlugin.bat` on Windows or `sh Scripts/GetDevelopmentPlugin.sh` on Linux or macOS from the repository root. Use `ModRuntime/Intermediate/Dist/ModRuntime/`.
2. Copy the distribution to `<game>/Plugins/ModRuntime/`. Enable `ModRuntime` in the UE C++ project's plugin settings or `.uproject`. Build the game's Editor target. A project with existing exports uses the host build command in [Build the host](#build-the-host).
3. By default, exports are discovered in project modules. To include plugin modules or exclude modules, put `<project-name>.modexport` next to the `.uproject`. Entries select enabled plugins by name or descriptor path. Exclusions can apply to the whole selection or one plugin. Check the selection with MHT. [Tool usage](Tools.md#modheadertool-mht)

~~~json
{
  "ExcludeModules": ["GameEditor"],
  "Plugins": ["Combat"]
}
~~~

Use `Config/DefaultGameMod.ini` and its `[ModExportMetadata]` section to add project-specific choices such as `+APIPermissions=ScoreWrite`. Publish stable IDs and permissions for the capabilities you intend to support. [Export metadata definitions](../ModRuntime/Source/Runtime/ExportMetadata/Public/ModExportMetadataSchema.h)

## Declare and connect extensions

- **C++** includes `ModExportMacros.h` and declares a public member on a supported UE type. Add `MOD_EXPORT_API` for a callable API, `MOD_EXPORT_HOOK` for an operation in the actual gameplay path, or `MOD_EXPORT_EVENT` for a publisher the game invokes when the event occurs. Keep a C++ auto Hook's original implementation out of line in its `.cpp`. Set `NoPre`, `NoOn` or `NoPost` to close individual stages. Disabling all three omits the Hook from the SDK and keeps the original operation. The [TestSuite export example](../TestSuite/Source/Common/Exports/ModTestActor.h.in) shows API, Hook and Event declarations, including the Event `HostEndpoint`.
- **Blueprint** opens **蓝图Mod导出** in the Blueprint Editor. Create the independent declaration and set its scope, signature and permission policy. Implement an API in its implementation graph. Place and connect **Hook Point** or **Publish Event** in the gameplay graph, and provide original behavior for a Hook. Compile and save the asset. Export collects connected Hook and Event declarations from saved assets. Preserve published declaration identities when moving or renaming assets.
- **Runtime** registers the live object for a World API through the host subsystem and retains the returned registration. Before World preparation, define any content slots and authorized Patch anchors in the extension subsystem. Call `Prepare`, check readiness, and gate gameplay on success. Wire the handshake or save policy at the game's own admission points if used. [Runtime contracts](Contracts.md)

For example, add this declaration to the public section of a reflected Actor with a World identity, then define `ChangeScore` in its `.cpp` and call it from gameplay. The original implementation can update the score and return the new value.

~~~cpp
MOD_EXPORT_HOOK()
int32 ChangeScore(int32 Delta);
~~~

## Build the host

Once the project declares exports, build its Editor and Game targets with MBT `build-project-host` for each needed platform, configuration and architecture. Run it on a build machine with the matching UE installation and target SDK. Direct UBT, IDE and Live Coding builds of an exporting host can report that MBT is required. Build an updated Editor before relying on new exports. [Build command and limits](Tools.md#modbuildtool-mbt)

## Generate the game SDK

1. Open the matching game Editor. Choose **Tools → 构建 Mod 开发插件** and save when prompted. The task can request an Editor update and restart if the current modules are stale. Fix invalid or changed saved inputs before retrying.
2. Use the verified bundle under `Saved/ModTools/DevelopmentKit/<plugin-name>/<fingerprint>`. For a headless build that also verifies a Game target using the generated host SDK, run MDT `build-development`. To publish explicitly versioned SDK output from existing target builds, use MDT `plan` and `build`. [SDK commands](Tools.md#modsdktool-mdt)
3. Use `Config/ModSDK.json` to pin a released plugin name, SDK version or native namespace when needed. Keep the same public module and reflection identities in both variants. Install the bundle's `Host/Plugins/<game-sdk>/` in the host used to build and cook the release. Use the two plugins under `Plugins/` in an independent authoring project. [SDK settings schema](../ModRuntime/Tools/ModSDKTool/Protocol/sdk-settings.schema.json)

## Verify and hand off

Inspect the bundle with MDT. In a clean author project with the matching Editor, enable both plugins and resolve the exported types and extension IDs. For an end-to-end check, prepare the matching staged game and author kit, package a small mod and load it in that game. Confirm the expected World behavior, a denied or incompatible case, and shutdown. Use the target release build for the final check. [Publisher workflow](ModPackaging.md) · [Mod author guide](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md)
