<!-- Copyright (c) 2026 Nelaric Contributors -->

# Template-style ModRuntime host

This UE C++ project enables ModRuntime in its project descriptor. The Game, Editor and module rules use ordinary UE settings. The project ships without a `.modexport`, `Config/DefaultGameMod.ini`, or `Config/ModSDK.json`. [Sample declarations](Source/ZeroConfigHost/ZeroConfigExports.h)

1. Install a ModRuntime distribution under `Plugins/ModRuntime` and enable it. Open the Editor once to build a project without exports.
2. Use `#include "ModExportMacros.h"` and a `MOD_EXPORT_API()`, `MOD_EXPORT_HOOK()` or `MOD_EXPORT_EVENT()` declaration. The Blueprint Mod Export panel can also save declarations. Connect each Blueprint Hook or Event node where gameplay should invoke it.
3. Choose **Tools → 构建 Mod 开发插件**. The notification opens the output or the build log. A running task can be cancelled from the same notification.

The menu kit in `Saved/ModTools/DevelopmentKit` includes the authoring plugins, public native headers, the SDK Contract, and the shared Runtime source under `Host/Plugins`. The menu uses the live Editor and compares contract generations for the active Editor and the Development Game. The standalone `build-development` integration command additionally verifies Game linkage. Its `Result.json` records the isolated project and Game link receipt.

## First build and CI

If native exports were added before the first successful Editor launch, run MBT from the installed ModRuntime tools. Supply the engine and project paths and the native platform and architecture.

```text
ModBuildTool build-project-host --engine <UE> --project <game.uproject> --target ZeroConfigHostEditor --platform Win64 --architecture x64 --configuration Development
ModBuildTool build-project-host --engine <UE> --project <game.uproject> --target ZeroConfigHost --platform Win64 --architecture x64 --configuration Development
ModSDKTool build-development --engine <UE> --project <game.uproject>
```

Close the Editor before building that project's native Editor binaries in place. On UE 5.6.1, UBT evaluates target and module rules before executing plugin pre-build steps. UHT supplies reflection data and generated compilation units. MBT uses the actual action graph for Hook substitution and verifies the linked binaries. Direct UBT, IDE builds, and Live Coding diagnose exporting projects that require MBT. Let UAT consume the verified build with `-nocompile` and `-nocompileeditor`. [UBT target properties](https://dev.epicgames.com/documentation/unreal-engine/unreal-engine-build-tool-target-reference?application_version=5.6)

MBT logs each rules adjustment. The standalone integration build applies it to its mirror. In-place host builds and confirmed Editor updates insert a marked call in an unambiguous `ReadOnlyTargetRules` constructor when an exporting native module needs automatic integration. Projects with unusually structured rules can call `ExportMetadata.ConfigureExportModule(this, Target)` in their constructor. Existing `ConfigureTarget` integrations and CI Metadata Bundle commands remain available. Headless metadata preparation uses Development Editor. The menu uses the running Editor's configuration and preserves it if an update is needed. The in-place Game build accepts a target configuration supported by the installed engine. Set UE's default target for a type if multiple custom targets remain ambiguous.

## Configuration and game policy

| Existing input | Default behavior and override |
| --- | --- |
| `<project>.modexport` | MHT scans project modules under `Source`. Use this file to select additional plugins by name or descriptor path and to disable exports per module. |
| `Config/DefaultGameMod.ini` | ExportMetadata provides World and LocalPlayer API candidates, GameThread and ReturnError, and immediate or next-tick events. Explicit empty values and array clears are respected. Business failures and capabilities remain explicit. |
| `Config/ModSDK.json` | An optional SDK identity and version. The plugin name defaults to a UE ProjectID or the primary Runtime module. Preserve a released `pluginName` and `nativeNamespace` when moving or renaming a project. |
| `[ModLoader]` in `DefaultGame.ini` | The staged release can supply release identity. The game controls package grants, native-code trust, multiplayer admission, content and patch rules, and save migration. |

World APIs on a `UWorldSubsystem` resolve the exact subsystem in the caller's World. Other providers use explicit registration. Standalone Worlds prepare extensions on their first gameplay tick when the game has yet to prepare them. Explicit preparation and caller policies remain available. The default caller policy uses the admitted Mod instance and its configured World grants.

For release, run UE Cook and Stage on the verified Game project using a release version. Give `ModSDKTool publish-game-release` the verified Game receipt and the versioned Asset Registry. MDT checks the registry against the project's cook in `Saved/Cooked` and writes the same release identity to the stage and authoring kit. [SDK and release workflow](../../UnrealModFramework/Plugins/ModRuntime/Tools/ModSDKTool/README.md)

## Integration test

Run from the repository root with a full UE install, four freshly built native tools and the matching build-host libclang.

```text
python Test/ZeroConfigHost/run.py --engine <UE> --tools <tool-output-root> --libclang <libclang-file> --work <new-work-directory>
```

The runner builds the untouched template, checks the empty Blueprint snapshot, saves a Blueprint through the panel's declaration API, and invokes the actual Editor menu. It checks that the open Editor and its binaries are reused, the two Blueprint entry points produce the same snapshot, and the SDK is published without Game link evidence. It repeats the menu build, rejects a completed task's replay, and checks that the exporter refuses a dirty Blueprint package. It then adds C++ exports and checks the direct UBT diagnostic and the cancelled update. It checks the produced API, Hook and Event contract, Game linkage with the SDK Runtime, actual C++ Hook dispatch and World isolation, repeat builds, concurrent build rejection, cancellation, failure recovery, and removal or exclusion of old exports. Finally, the disposable Editor fixture accepts one in-place update, exits normally, and verifies that the restarted process produces the same public contract as the independent integration build. [Repository workflows](../../Docs/DevelopmentWorkflow.md)
