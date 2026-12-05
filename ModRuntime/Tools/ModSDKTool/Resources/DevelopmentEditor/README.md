<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# Mod author guide

## Install the game SDK

Use the UE Editor build, platform and architecture specified by the game's publisher. Copy the game SDK plugin into `<project>/Plugins/`, enable it, and reopen the project. Add `GameExport` to your C++ module's `.Build.cs` dependencies for the public SDK headers and calls. If the publisher supplies a separate `ModDevelopmentSDKEditor` plugin with a versioned release SDK, install and enable it alongside the game SDK.

Editing works with a development SDK. Packaging requires the publisher's release SDK, UE's bundled Python 3.11, system OpenSSH and access to the SDK's build service. Set up the SSH identity as directed by the publisher, for example through the workstation's SSH agent. The connection is noninteractive and uses the SDK's host key. The publisher supplies the target compilers and platform SDKs.

## Create the content

1. Create or enable a content-only project plugin that can contain content. Keep its own `/<PluginName>/` package root. For a project with all assets under `/Game/`, use **打包当前工程内容**. The packager maps project content into a Mod root named after the project. The project or plugin name must start with an ASCII letter and contain at most 64 ASCII letters, digits or underscores.
2. Save assets and maps. Use game types and assets explicitly available in the released SDK or publisher's base content. Keep the Mod's supplied assets within its package root. The build service needs at least one asset or map.
3. For extensions, create a JSON manifest and use the game SDK's published IDs, types and permissions. For Blueprint lifecycle callbacks, create a concrete Blueprint derived from **Mod Instance** in the selected content. The packager collects eligible classes when preparing the Mod.

## Declare and bind extensions

Select the manifest when packaging. Use `schemaVersion` 2 for new declarations. The editor accepts versions 1 and 2. The publisher's SDK supplies omitted signatures for Hook, Event and service contracts, and rejects conflicting supplied signatures.

| Manifest entry | What to declare |
| --- | --- |
| `contracts` | The SDK Hook or Event `id`. If supplied, `signature` matches the SDK `signatureHash`. |
| `dependencies` | A required or optional `modId`. `minimum` is inclusive, `before` exclusive, and `required` defaults to true. |
| `services` | Service `id`, provider Mod ID in `provider`, and the SDK `typeId`. The signature is its `serviceSignature`. The same version range and requirement fields apply. |
| `provides` | In version 2, the offered service `id`, `typeId` and `version`. An offer can specify `permission` or a backing `patch`. |
| `content` | Game `slot`, logical `id` and `action` (`provide`, `replace` or `disable`). Set `asset` to a Mod soft object path for provide or replace. An optional `priority` participates in the slot's rules. |
| `patches` | Patch `id`, authorized `anchor` and one effect. Use `actorClass` for spawning. Version 2 also supports `componentClass` for an attachment or `dataId` and `dataAsset` for a cooked data registration. Use `conflictKey` and `required` for the conflict and failure policy, and `after` for ordering on the same anchor. Version 2 can require declared services with `requiresServices` or set `waitSeconds` above zero and at most 3600 for an optional Patch's first anchor. |
| `incompatible`, `requiredGrants` | In version 2, list conflicting `modId` entries and required permission `id` entries respectively. |

During **On Mod Register**, bind authorized Hook or Event handlers using **Register Mod Extension** and the SDK's callback type. Use the returned token to unsubscribe. An observer reads the payload. A modifier returns the matching value and a cancellation handler supplies a valid result when cancellation is granted. A projected World object is read-only and expires when the callback returns. Use the generated projection node to read it.

Provide a declared World service in **On Mod Register** with **Provide Mod Service**, or declare a compatible Patch Actor as its provider. Acquire a matching typed service with the SDK's **Acquire Service** node during **On Mod Bind**. Use the binding only in that World. Release gameplay and asset references in **On Mod Before Unload**.

## Independent native callbacks

Use a release that permits native execution. Put C17 or C++20 sources and headers in `Native/` beside `Content/`, and include the same contracts in a version 2 declaration. The service compiles and signs from source. It accepts approved system imports and rejects prebuilt libraries, arbitrary build scripts, UE native mod modules and third-party dynamic dependencies.

Include `ModExtensionABI.h` and `<ProjectName>.modextensionsabi.h`. Export `UMF_RegisterExtensionsV1` with the header's export and calling convention macros. Check the host table's version and size before registering the exact IDs and signatures. Use generated host function tables for game APIs. Keep C++ exceptions and object layouts inside their owning library. The game owns UE objects.

Registration and callbacks run on the Game Thread per World. Treat callback buffers and object and continuation handles as borrowed for that call. When wrapping a Hook, call `Next` exactly once. A wrapper or replacement returns `UMF_ExtensionWrite` with the complete result in the generated layout. When permitted, a `Pre` callback can return `UMF_ExtensionStop` with a valid cancellation result. A registered close callback runs after dispatch drains. Quiesce work started by the native extension before that callback returns.

## Package, install and verify

1. Choose **Mod → 打包 Mod…**. Select the enabled content plugin or current project content, enter a three-part version such as `1.0.0`, choose the manifest if used, and click **开始打包**. The publisher receives the selected assets, declarations and permitted source.
2. Use the completed `Saved/PackagedMods/<name>-<version>.mod` by default, or the output directory you chose. The job succeeds only after every target in the release SDK passes. Use a new version or destination for a new build. In case of errors, use `Saved/ModPackaging/<task>/Editor.log` and `Result.json` to report the failure to the publisher. Install only a completed `.mod` file.
3. Close the game and copy the file into the publisher's installation path. For the default layout, use `Mods/` beside the actual Windows or Linux game executable, or `~/Library/Application Support/Epic/<project>/Mods/` on macOS. Start the matching game release and exercise the extension and its content. If loading fails, check the game's log for a release, dependency, grant or package identity mismatch. Test a new version in a fresh game process.

## Headless packaging

Use the matching author project and the same release SDK as for interactive packaging. Use a fresh output path. Paths in this version 5 request are resolved from the author project. For project mode, set `packageProject` to `true` and use the project name for `pluginName`. Set `extensionsFile` to the manifest path when using extensions. Use a whole-number timeout from 1 to 1440 minutes.

~~~json
{
  "format": "UMF.ModPackageBuildRequest",
  "schemaVersion": 5,
  "packageProject": false,
  "pluginName": "MyMod",
  "modVersion": "1.0.0",
  "extensionsFile": "",
  "outputFile": "Saved/PackagedMods/MyMod-1.0.0.mod",
  "timeoutMinutes": 120
}
~~~

~~~text
UnrealEditor-Cmd "<AuthorProject.uproject>" -run=ModPackage -Request="<Request.json>" -unattended -NullRHI
~~~
