<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Tools.zh-CN.md)

# Files and command-line tools

[Documentation](../README.md) · [Game developer guide](../GameDeveloperGuide.md) · [Configuration](Configuration.md) · [SDK packaging](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#headless-packaging)

## Pick the right tool

Use **Mod → 生成 Mod SDK** in the game Editor for an authoring plugin. Use **打包Mod** in the author Editor for a `.mod`. The latter runs the SDK's `ModPackage` commandlet. A Mod author does not need a framework checkout or ModTool.

For game builds and automation use **ModTool**. The examples assume its directory is on `PATH`. Replace angle-bracket values with real paths. Quote paths with spaces. Use the executable for the build host.

| Location | Contents |
| --- | --- |
| `<game>/Plugins/ModFramework/Tools/` | Prebuilt release executable `ModTool.exe` or `ModTool`. In a checkout or development export look under `Tools/build/ModTool/`. |
| `<game>/Intermediate/ModTools/` | Generated sources under `Sources/`, target inputs under `ModHeaderTool/`, author contract work under `SDKContracts/` and task state under `DevelopmentSDK/`. |
| `<game>/Saved/ModTools/DevelopmentSDK/<platform>/<plugin>/` | Copy-ready toolbar output, e.g. `Windows_x86_64` as platform. `Manifest.json` records the build and capabilities. |
| `<author>/Saved/ModPackaging/<task>/` | Toolbar request `Request.json`, `Editor.log` and `Result.json`. A direct commandlet run writes the result beside its request. |
| `<author>/Saved/PackagedMods/` | Finished archives. See [installation paths](../GameDeveloperGuide.md#install-and-admit-packages) for the game. |

## Build and diagnose the host

The four groups are `header`, `source`, `build` and `sdk`. Read the [command definitions](../../UnrealPlugins/ModFramework/Tools/Source/App/CommandDefinition.cpp) for the exact revision. Run each example independently with its required inputs.

~~~text
ModTool build build-project-host --engine "<UE>" --project "<game.uproject>" --target ScoreGameEditor --platform Win64 --configuration Development --architecture x64
ModTool header scan --project "<game.uproject>" --metadata-options "<MetadataOptions.json>"
ModTool header check-metadata-options --project "<game.uproject>" --metadata-options "<MetadataOptions.json>"
ModTool build hash-file --file "<archive.mod>"
~~~

Use the actual Editor target name. The matching Editor's `ModExportOptions` commandlet writes `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json`. `scan` finds lexical markers. A normal UHT build invokes `header generate` on a generation request to resolve declarations. `source analyze-hooks` consumes a Hook analysis request with compilation details. Keep generated requests tied to their target. The `build` group's metadata commands are for transferring verified Editor inputs between builds.

Syntax errors return 64. `check-metadata-options` returns 2 for a missing or stale snapshot. Check the exit code, diagnostic stream and structured result together. Progress goes to stderr. A file hash only identifies bytes.

## Select an SDK workflow

~~~text
ModTool sdk build-author-sdk --project "<game.uproject>" --engine "<UE>"
ModTool sdk build-development-sdk --project "<game.uproject>" --engine "<UE>"
ModTool sdk plan-bundle --project "<game.uproject>"
ModTool sdk build-bundle --project "<game.uproject>"
ModTool sdk inspect-bundle --bundle "<bundle>"
~~~

- **Author plugin** — `build-author-sdk` is the toolbar route. It prepares export contracts and builds for the selected Editor. Look for `Intermediate/ModTools/DevelopmentSDK/AuthorResult.json` on success. For WASM, the publisher supplies `WASI_SDK_PATH` or lets the tool provision its pinned WASI SDK 33.
- **Development integration** — `build-development-sdk` builds native Development Editor and Game targets in a separate workspace and verifies the Game runtime. Inspect the returned paths and `capabilities` in the bundle manifest. Distinguish `hostFinalLinkVerified`, `gameSdkRuntimeBuilt` and `runtimeBindingVerified`.
- **Existing artifacts** — Build the matching Editor and Game first. Use `plan-bundle` to validate generated inputs, `build-bundle` to assemble the SDK and `inspect-bundle` to review it. With an explicit SDK version the normal bundle directory is `Intermediate/ModTools/ModSDKTool/<plugin>/<version>/`. A versioned bundle separates `Host/Plugins/` from `Plugins/` and carries `Contract/SDKContract.json`.

## Publish a staged game

Install the bundle's host variant in the game and build a verified monolithic Game with the runtime plugin enabled. Keep the original link products. Cook the release with a release version and retain the real registry. Run on the matching author host when supplying WASM tools.

~~~text
ModTool sdk publish-game-release --bundle "<bundle>" --host-link-receipt "<link.json>" --asset-registry "<game>/Releases/<version>/<cook platform>/AssetRegistry.bin" --staged-project "<staged game project>" --support "<support.json>" --output "<new SDK directory>"
~~~

- Supply the `UMF.UbtHostLinkReceipt` JSON corresponding to that exact Development or Shipping Game. The staged project contains the cooked content. The tool checks platform, architecture and backend. The registry's parent directories supply the cook platform and base release version.
- The support file is a JSON object. Use `{}` when no override is needed. `macTeamId` can supply a Mac team identifier. Under `compatibility`, ranges keyed by `baseReleaseVersion` or `sdkVersion` can set inclusive `minimum` and exclusive `before`. Only declare combinations you have qualified.
- Use a fresh output outside the bundle and stage. The publisher writes `Plugins/`, `SDKContract.json`, `GameRelease.json` and `Releases/` to the release SDK. Keep all supplied plugins together. Avoid overwriting an existing release.
- Ship `ModRuntimeRelease.json` alongside the desktop executable, in `Contents/Resources/` for a Mac app or under `Content/` on Android. iOS/iPadOS uses `Content/modruntimerelease.json`. Include mobile metadata before final packaging. With no file the loader can derive a local identity from the project. A malformed file fails validation.

[Release implementation](../../UnrealPlugins/ModFramework/Tools/Source/SDK/Packaging/ReleaseSDK.cpp) · [Compatibility](../Compatibility.md) · [Troubleshooting](../Troubleshooting.md)
