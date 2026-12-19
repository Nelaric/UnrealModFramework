<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Tools.zh-CN.md)

# Files and command-line tools

[Documentation](../README.md) · [Game developer guide](../GameDeveloperGuide.md) · [Configuration](Configuration.md) · [SDK packaging](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#headless-packaging)

## Pick the right tool

In the game Editor, click **Mod → 生成 Mod SDK** to generate an authoring plugin. In the author Editor, click **打包Mod** (which wraps the SDK's `ModPackage` commandlet) to build a `.mod` archive. Mod authors don't need a framework checkout or `ModTool`.

For game builds and CI/release automation, use **ModTool**. The examples below assume its directory is on `PATH`—substitute real paths for placeholders, quote any path with spaces, and run the binary built for your host OS.

| Location | Contents |
| --- | --- |
| `<game>/Plugins/ModFramework/Tools/` | Prebuilt release executable (`ModTool.exe` or `ModTool`). In a repo checkout or development export, look under `Tools/build/ModTool/`. |
| `<game>/Intermediate/ModTools/` | Generated sources (`Sources/`), target inputs (`ModHeaderTool/`), author contract work (`SDKContracts/`), and task state (`DevelopmentSDK/`). |
| `<game>/Saved/ModTools/DevelopmentSDK/<platform>/<plugin>/` | Copy-ready toolbar output (e.g., `Windows_x86_64`), with `Manifest.json` recording the build and capabilities. |
| `<author>/Scripts/Lua/` | Lua sources for [games with Lua support](../../UnrealPlugins/ModExtensions_Lua/README.md). The SDK keeps generated editor hints in `Resources/Authoring/<key>/Generated/Game.lua`. |
| `<author>/Services/` | `.modservice` declarations imported from other authors. |
| `<author>/Saved/ModPackaging/<task>/` | Toolbar run artifacts: `Request.json`, `Editor.log`, and `Result.json`. Direct commandlet runs write `Result.json` next to the request file. |
| `<author>/Saved/PackagedMods/` | Players [install the `.mod`](../GettingStarted/Player.md). For exported services the packager also writes `<project>.modservice` next to the archive and reports its path in `serviceDeclarations`. |

## Build and diagnose the host

ModTool commands are split into four groups: `header`, `source`, `build`, and `sdk`. Check [CommandDefinition.cpp](../../UnrealPlugins/ModFramework/Tools/Source/App/CommandDefinition.cpp) for the exact flags in your revision. Each example below can be run on its own once its inputs exist:

~~~text
ModTool build build-project-host --engine "<UE>" --project "<game.uproject>" --target ScoreGameEditor --platform Win64 --configuration Development --architecture x64
ModTool header scan --project "<game.uproject>" --metadata-options "<MetadataOptions.json>"
ModTool header check-metadata-options --project "<game.uproject>" --metadata-options "<MetadataOptions.json>"
ModTool build hash-file --file "<archive.mod>"
~~~

Substitute your actual Editor target name. Running the matching Editor's `ModExportOptions` commandlet writes `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json`. `header scan` checks lexical markers, while regular UHT builds call `header generate` on a generation request to resolve declarations, and `source analyze-hooks` consumes a Hook analysis request with compilation info—keep generated requests paired with their target. The metadata commands under `build` transfer verified Editor inputs between builds.

CLI syntax errors exit with code 64, and `check-metadata-options` exits with code 2 if the snapshot is missing or stale. Check the exit code, stderr diagnostics, and structured JSON output together (progress prints to stderr). Keep in mind that `hash-file` only hashes raw bytes.

## Select an SDK workflow

~~~text
ModTool sdk build-author-sdk --project "<game.uproject>" --engine "<UE>"
ModTool sdk build-development-sdk --project "<game.uproject>" --engine "<UE>"
ModTool sdk plan-bundle --project "<game.uproject>"
ModTool sdk build-bundle --project "<game.uproject>"
ModTool sdk inspect-bundle --bundle "<bundle>"
~~~

- **Author plugin** — `build-author-sdk` is what the toolbar runs: it prepares export contracts and builds for the active Editor, writing `Intermediate/ModTools/DevelopmentSDK/AuthorResult.json` on success. For WASM support, set `WASI_SDK_PATH` or let the tool provision its pinned WASI SDK 33.
- **Development integration** — `build-development-sdk` builds native Development Editor and Game targets in a separate workspace and verifies the Game runtime. Check the returned paths and `capabilities` in the bundle manifest, paying attention to `hostFinalLinkVerified`, `gameSdkRuntimeBuilt`, and `runtimeBindingVerified`.
- **Existing artifacts** — Build the matching Editor and Game first, then run `plan-bundle` to validate generated inputs, `build-bundle` to assemble the SDK, and `inspect-bundle` to review it. With an explicit SDK version, bundles land in `Intermediate/ModTools/ModSDKTool/<plugin>/<version>/`, separating `Host/Plugins/` from `Plugins/` and including `Contract/SDKContract.json`.

## Publish a staged game

Install the bundle's host variant into the game, enable the runtime plugin, and build a verified monolithic Game while keeping the original link receipts. Cook the release with a release version, keep the real `AssetRegistry.bin`, and run on the matching author host if you are shipping WASM tools:

~~~text
ModTool sdk publish-game-release --bundle "<bundle>" --host-link-receipt "<link.json>" --asset-registry "<game>/Releases/<version>/<cook platform>/AssetRegistry.bin" --staged-project "<staged game project>" --support "<support.json>" --output "<new SDK directory>"
~~~

- Pass the `UMF.UbtHostLinkReceipt` JSON from that exact Development or Shipping Game build, along with the staged project holding the cooked content. The tool validates platform, architecture, and content backend, and reads the cook platform and base release version from the asset registry's parent directories.
- `--support` points to a JSON object (use `{}` if no overrides are needed). `macTeamId` sets a Mac signing team ID; under `compatibility`, entries keyed by `baseReleaseVersion` or `sdkVersion` can specify inclusive `minimum` and exclusive `before` bounds. Only declare combinations you have actually tested.
- Point `--output` to a fresh directory outside the bundle and stage. The command writes `Plugins/`, `SDKContract.json`, `GameRelease.json`, and `Releases/` into the release SDK—keep all emitted plugins together and avoid overwriting an existing release.
- Ship `ModRuntimeRelease.json` next to the desktop executable, inside `Contents/Resources/` for a Mac `.app`, or under `Content/` for Android (iOS/iPadOS uses lowercase `Content/modruntimerelease.json`). Include mobile metadata before final APK/IPA packaging. If the file is missing, the loader can infer a local identity from the project; a malformed file fails validation.

[Release implementation](../../UnrealPlugins/ModFramework/Tools/Source/SDK/Packaging/ReleaseSDK.cpp) · [Compatibility](../Compatibility.md) · [Troubleshooting](../Troubleshooting.md)
