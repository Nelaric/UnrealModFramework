<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# UnrealModFramework

[![Version](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fapi.github.com%2Frepos%2FNelaric%2FUnrealModFramework%2Fproperties%2Fvalues&query=%24%5B0%5D.value&label=version&color=blue)](https://github.com/Nelaric/UnrealModFramework/custom-properties)
[![UE 5.6+](https://img.shields.io/badge/UE-5.6%2B-313131?logo=unrealengine&logoColor=white)](UnrealModFramework/UnrealModFrameworkDev.uproject)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![PRs welcome](https://img.shields.io/badge/PRs-welcome-brightgreen.svg)](CONTRIBUTING.md)
[![Release](https://img.shields.io/github/v/release/Nelaric/UnrealModFramework?include_prereleases=true&display_name=tag)](https://github.com/Nelaric/UnrealModFramework/releases)

UnrealModFramework lets Unreal Engine games expose C++ and Blueprint APIs, Hooks, and Events to mods. Integrating `ModRuntime` lets a host game validate and mount `.mod` packages and run World-scoped extensions. Mod authors work in a standalone UE project using the target game's generated SDK and the independently built `ModDevelopmentSDKEditor` plugin. The development baseline is UE 5.6.

## Quick start

1. Install the ModRuntime distribution for the build computer in `Plugins/ModRuntime` and enable it in your UE C++ project.
2. Declare C++ exports with the macros in `ModExportMacros.h`, or save declarations in the Blueprint editor's **蓝图Mod导出** panel.
3. Choose **Tools → 构建 Mod 开发插件** in the game Editor. The build publishes a verified development kit in `Saved/ModTools/DevelopmentKit`.

Open the Editor once after enabling the plugin. If C++ exports are already present before the first Editor build, use MBT's `build-project-host` to prepare the module rules and build the Editor. The Editor menu extracts saved Blueprint declarations in the open project and generates the SDK from validated Editor and Game contract inputs. If the loaded Editor is stale, the task asks before closing it and can update the real Editor target once before resuming. The standalone development command also verifies a linked Game Runtime. [Template project and CI commands](Test/ZeroConfigHost/README.md)

### Build the repository's tools

Clone the repository and run Setup from its root with the C++20 toolchain for your build host.

```sh
git clone https://github.com/Nelaric/UnrealModFramework.git
cd UnrealModFramework
```

| Build host | C++ toolchain | Setup |
| --- | --- | --- |
| Windows | MSVC and the Windows SDK | `.\Setup.bat` |
| Linux | GNU `g++` | `sh Setup.sh` |
| macOS | AppleClang from Xcode or Xcode Command Line Tools | `sh Setup.sh` |

On macOS, Setup and host builds use the active developer directory by default. If `CXX` is set, point it to AppleClang.

Setup reuses CMake 3.20 or later from its cache or `PATH`; when none is available, it downloads a pinned archive and verifies its SHA-256 digest. It prefers Ninja and falls back to NMake on Windows or Make on Linux and macOS. [CMake package manifest](Setup/CMakePackages.txt)

On x64 and ARM64 Windows, Linux (glibc), and macOS hosts, Setup also downloads and verifies `libclang` and matching Clang resource headers from LLVM 21.1.8. It caches them under `.tools/libclang/` for offline reuse and writes a relative path file that UHT reads automatically. The initial download requires network access. [libclang package manifest](UnrealModFramework/Plugins/ModRuntime/Tools/LibClangPackages.txt)

Setup builds the four Release executables under `UnrealModFramework/Plugins/ModRuntime/Tools/build/<tool>/`.

### Build the development host

After Setup, use MBT with full UE 5.6.1 or a verified Editor SDK to prepare metadata. The normal Editor and Game builds each validate the bundle and generate their own native bindings. A standalone minimal Game SDK can build the Game target. [Local build and automation commands](Docs/DevelopmentWorkflow.md#build-locally)

UBT compiles generated host code in its owning module. The game's shared SDK Runtime compiles the Client implementation. [Development and Release Validation](Docs/DevelopmentWorkflow.md)

## Get ModRuntime from a development branch

Run Setup on the target branch, then run the export script from the repository root.

| Build host | Export command |
| --- | --- |
| Windows | `.\Scripts\GetDevelopmentPlugin.bat` |
| Linux and macOS | `sh Scripts/GetDevelopmentPlugin.sh` |

The script exports the plugin source, four tools, libclang and its resource headers to `Dist/ModRuntime`. Run it on the operating system and architecture where the tools will execute. Source installations prepare missing tools during the build when CMake and the native toolchain are available. [Game integration](Test/ZeroConfigHost/README.md)

## Export APIs, Hooks, and Events

MHT discovers project modules under `Source`. The optional `<project>.modexport` selects additional plugins by name or descriptor path and supports global and per-plugin module exclusions. `Config/DefaultGameMod.ini` can replace individual candidate lists through UE's normal config hierarchy. [Module selection](UnrealModFramework/Plugins/ModRuntime/Source/ModRuntimeUht/README.md#module-selection)

### Export a C++ Hook

Place `MOD_EXPORT_HOOK()` before a member declaration on a type with a World identity, and define the function out of line in its `.cpp` file. The sample also exposes the member to Blueprints with `BlueprintCallable`.

```cpp
MOD_EXPORT_HOOK()
UFUNCTION(BlueprintCallable, Category = "Character|Health")
EXPORTTEST_API float ChangeHealth(float Delta);
```

In `ExportTest`, this declaration derives `hook/game.character/change-health` from the configured World type ID and member name. Both C++ and Blueprint calls enter the same dispatcher. With the required grants, mods can modify inputs or cancel the call in `Pre`, replace the original implementation in `On`, and observe the result in `Post`.

Pass `NoPre`, `NoOn`, or `NoPost` in the macro to disable individual stages. For example, `MOD_EXPORT_HOOK(NoOn)` always runs the original function once `Pre` allows the call to proceed. Passing all three flags compiles the original function directly and omits the Hook from the SDK. When renaming a member, list its previous names in `CompatibleNames = ("ChangeHealth")`; former IDs retain their contracts and grants as long as the signature and stage policy remain compatible. [Hook contract and payloads](UnrealModFramework/Plugins/ModRuntime/Tools/ModHeaderTool/README.md#world-extension-artifacts)

### API and Event export fields

Field names and allowed values are case-sensitive. [ModExportMetadataSchema.h](UnrealModFramework/Plugins/ModRuntime/Source/Runtime/ExportMetadata/Public/ModExportMetadataSchema.h)

| Macro | Required fields | Optional fields |
| --- | --- | --- |
| Shared (API and Event) | — | `ExportVersion` (defaults to `"1.0.0"`), `DisplayName`, `Description` |
| `MOD_EXPORT_API` | `Scope` when the owner has no unambiguous lifetime | `Thread` (`GameThread`), `FailureRule` (`ReturnError`), `FailureReturn`, `Permissions`, `FullView`, `CompatibleNames` |
| `MOD_EXPORT_EVENT` | — | `SourceScope` (`World`), `PublishRule` (`Immediate`), `PayloadType`, `ExportId`, `Permission`, `PublishPermission`, `UnsubscribeRule`, `Authority` (`Server`), `HostEndpoint`, `HostCommitPayload` |

MHT validates active declarations against the selected target. `HostCommitPayload` is reserved in the current generator and requires `HostEndpoint`. World-scoped Hooks and Events execute on the game thread. [Generated Event publishers](UnrealModFramework/Plugins/ModRuntime/Tools/ModHeaderTool/README.md#generated-c-event-publishers)

## Build and load a mod

Install the kit's authoring plugins in the Mod project. The **Mod → 打包 Mod…** dialog uses the base release and SDK contract shipped with a published release kit. To publish one, build the production Game through MBT, perform the UE release Cook and Stage, then pass the verified Game link receipt and real Asset Registry to MDT. [SDK and release commands](UnrealModFramework/Plugins/ModRuntime/Tools/ModSDKTool/README.md)

Place packaged mods in `Mods/` beside the game executable. World subsystems resolve in their own World. Standalone worlds prepare extensions on their first gameplay tick if the game has yet to prepare them. Actor and component selection, multiplayer admission, save migration, and native-mod trust remain game policies. [Loader configuration](Docs/CodingStandards/Modules.md#mod-loader)

## Repository layout

| Location | Contents |
| --- | --- |
| [UnrealModFrameworkDev.uproject](UnrealModFramework/UnrealModFrameworkDev.uproject) | Development host with the `ExportTest` integration |
| [ModRuntime](UnrealModFramework/Plugins/ModRuntime/) | Game runtime, editor-side export modules, UHT adapter, and standalone tools |
| [TestMod](ExampleMods/TestMod/TestMod.uproject) | Independent authoring project with a character preview and native and Blueprint lifecycle callbacks |
| [Technical design](Docs/UnrealModFramework_设计文档.md) | Architecture and target-specific release criteria (Chinese) |
| [Performance benchmarks](Test/Performance/ue-call-benchmark.md) | Standalone UE call measurements with a [reproduction procedure](Docs/DevelopmentWorkflow.md#run-the-call-benchmark) |

`Binaries`, `Intermediate`, `Saved`, and `Dist` contain generated output.

## Standalone tool guides

| Tool | Role |
| --- | --- |
| [ModHeaderTool (MHT)](UnrealModFramework/Plugins/ModRuntime/Tools/ModHeaderTool/README.md) | Scans declarations and generates host code, public contracts, and native ABI artifacts |
| [ModBuildTool (MBT)](UnrealModFramework/Plugins/ModRuntime/Tools/ModBuildTool/README.md) | Drives UE builds with generated Hook sources, verifies generated archives, and checks final links |
| [ModSourceTool (MST)](UnrealModFramework/Plugins/ModRuntime/Tools/ModSourceTool/src/Cli/CommandLine.cpp) | Rewrites Hook source copies, analyzes failure returns and exceptions, and generates host-link headers |
| [ModSDKTool (MDT)](UnrealModFramework/Plugins/ModRuntime/Tools/ModSDKTool/README.md) | Plans, builds, and inspects SDK bundles and separately builds the authoring plugin |

## Contributing

See the [contribution guide](CONTRIBUTING.md), [Issue forms](https://github.com/Nelaric/UnrealModFramework/issues/new/choose), and [PR template](.github/pull_request_template.md) to prepare a focused change. The [development workflow](Docs/DevelopmentWorkflow.md) explains local checks, trusted PR builds, and documentation publishing.

## API documentation

The published site includes the API entry pages, public headers, and coding standards generated by Doxygen. [UnrealModFramework API](https://docs.nelaric.com/UnrealModFramework/API/) · [Repository API index](Docs/API/README.md)

The API Pages workflow publishes on pushes to `main` when `API_PAGES_ENABLED=true`. [Publishing configuration](Docs/Hosting/README.md)

## Star History

<a href="https://www.star-history.com/?repos=Nelaric%2FUnrealModFramework&type=date&legend=top-left">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/chart?repos=Nelaric/UnrealModFramework&type=date&theme=dark&legend=top-left" />
    <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/chart?repos=Nelaric/UnrealModFramework&type=date&legend=top-left" />
    <img alt="Star History Chart" src="https://api.star-history.com/chart?repos=Nelaric/UnrealModFramework&type=date&legend=top-left" />
  </picture>
</a>

## License

Project-authored material is licensed under the [MIT License](LICENSE) unless stated otherwise. Unreal Engine and third-party material retain their own terms; see [NOTICE.md](NOTICE.md).

## Thanks

Thanks to everyone contributing to UnrealModFramework, to Epic Games for Unreal Engine.
