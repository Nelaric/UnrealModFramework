<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Tools.zh-CN.md)

# Tools

Use the tools shipped with the same ModRuntime distribution. To build them from a checkout, see [tool setup](DevelopmentWorkflow.md#tool-setup). Run UE build operations on a computer with the full matching build environment and the SDK for the target. Each host build invocation selects one target configuration and architecture.

## ModHeaderTool (MHT)

The UHT adapter runs MHT for the active UE target. MHT validates C++ and saved Blueprint exports against that target and supplies the exported contract and matching host artifacts. An incomplete or unsupported export stops generation. A scan report is useful for diagnosis. A host build requires the generated artifact manifest.

Run these read-only diagnostics with the project and, for `scan`, the metadata-options JSON from a matching Editor export.

~~~text
ModHeaderTool discover <game.uproject>
ModHeaderTool scan <game.uproject> <MetadataOptions.json>
~~~

`discover` reports selected modules and the presence of export markers. `scan` reports declarations and option diagnostics. UHT locates MHT and the bundled libclang automatically. For local tool installations, `UMF_MHT_EXECUTABLE`, `UMF_MHT_LIBCLANG` and `UMF_MHT_CLANG_RESOURCE_DIR` must refer to the selected executable and a matching library and resource directory.

## ModSourceTool (MST)

The build runs MST to prepare C++ Hook sources and analyze source-level failures for export. Supply source that the active toolchain can analyze. Resolve reported errors at the affected declaration or return site. The distribution locates the tool automatically. `UMF_MOD_SOURCE_TOOL_EXECUTABLE` selects a local installation when needed.

## ModBuildTool (MBT)

Build an exporting host with the project, matching UE installation and the exact UE target tuple. Repeat for the Game target and each release tuple needed. The following example selects a Windows x64 Development Editor.

~~~text
ModBuildTool build-project-host --engine "C:/UE_5.6/Engine" --project "D:/Game/MyGame.uproject" --target MyGameEditor --platform Win64 --configuration Development --architecture x64
~~~

The command builds the actual UE target and verifies its generated host linkage on supported targets. Fix stale inputs or unsupported declarations before consuming its results. The independent host archive path supports COFF, ELF and thin Mach-O on x64 and ARM64 and requires matching compiler inputs. That path excludes LTO, precompiled headers, unity builds and C++ modules or header units. A verified link establishes the build association. Validate behavior in the actual game.

## ModSDKTool (MDT)

Run `plan` and `build` from the directory containing the game's `.uproject` after building the native Development Editor and the Game targets the SDK should cover. MDT uses the active UE records and complete target contracts. `plan` checks SDK inputs. `build` publishes the verified versioned bundle to `Intermediate/ModTools/ModSDKTool/<plugin-name>/<sdk-version>`. Identical inputs can reuse a verified bundle. Give changed inputs a new SDK version for versioned publication.

~~~text
ModSDKTool plan
ModSDKTool build
ModSDKTool inspect --bundle <bundle-directory>
~~~

`inspect` validates a published bundle and reports its identities and capabilities. In the authoring plugin, **Tools → Mod SDK** can plan or build against the selected game project using these same inputs. `build-development` performs the headless host and SDK workflow and checks the linked Game with the generated Runtime. It needs the matching C++ project and full UE build tools, including AutomationTool.

~~~text
ModSDKTool build-development --engine <UE-installation> --project <game.uproject>
~~~

To build the standalone authoring plugin for a specific Editor, supply its matching .NET host, UAT assembly, module record, architecture and MBT. Use the target Editor platform's machine. The output is the independently installable plugin at the package path. Replacement requires a filesystem that supports atomic directory publication. The game-specific SDK is a separate plugin.

~~~text
ModSDKTool build-editor --package <plugin-directory> --dotnet <dotnet> --automation-tool <AutomationTool.dll> --editor-modules <UnrealEditor.modules> --architecture <x64-or-arm64> --mbt <ModBuildTool>
~~~

The game Editor runs its SDK task automatically. The publisher's worker runs the release validation step that binds the SDK and the cooked game and writes the game release identity. [Game integration](GameIntegration.md) · [Publisher workflow](ModPackaging.md)

## Packaging entry points

Publishers run the packaging node and service scripts. The authoring editor submits builds itself and exposes a headless commandlet. The game-side `ModInspectCook` commandlet checks cooked inputs without installing them. [Publisher commands](ModPackaging.md#deploy-the-build-service) · [Author commands](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#headless-packaging)
