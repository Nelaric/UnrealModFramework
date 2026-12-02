<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# Mod Development SDK Editor

## Package a Mod

1. Enable the game SDK and ModDevelopmentSDKEditor from the publisher’s release kit in the supplied authoring environment. A development SDK supports editing. Publication requires the game’s build service.
2. Select an enabled content-only project plugin with its own package root, or choose **打包当前工程内容**. Save the assets or maps. Project mode migrates /Game content to a temporary plugin named after the project and rewrites extension and lifecycle paths.
3. For native callbacks, put C17 or C++20 sources in Native beside Content, use the SDK’s public headers and supply a schema 2 extension manifest. The service builds the libraries.
4. Choose **Mod → 打包 Mod…**, enter a three-part version and click **开始打包**. You can choose the extension manifest, output directory and timeout. The publisher receives the selected assets, native sources and declarations. Confirm that you may share these inputs.
5. The default output is `Saved/PackagedMods/<name>-<version>.mod`. Existing packages are immutable. On Windows and Linux install the file in Mods beside the game executable. On Mac use `~/Library/Application Support/Epic/<project>/Mods`.

The SDK connects to the publisher’s build service. All targets must pass before publication. Interrupted .partial files cannot load. `Saved/ModPackaging/<task>` contains Editor.log and Result.json. Send build diagnostics to the publisher if a node is unavailable.

## Headless operation

Use a fresh task directory. In project mode set packageProject to true and use the project name for pluginName. Relative paths resolve against the author project.

```json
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
```

```text
UnrealEditor-Cmd <AuthorProject.uproject> -run=ModPackage -Request=<Request.json> -unattended -NullRHI
```

## Extensions

The logical declaration supports schemas 1 and 2. The release SDK fills in omitted signatures and rejects mismatches.

- `contracts`: each entry carries a generated Hook/Event `id` and the SDK's `signatureHash` in the `signature` field.
- `dependencies`: each entry carries `modId`, optional inclusive `minimum` and exclusive `before` versions, and an optional `required` flag (`true` by default).
- `services`: each entry carries a service `id`, the provider Mod's ID as `provider`, the generated `typeId` and calling table `signature`, plus the same optional version range and requirement flag.
- `content`: each entry carries `slot`, `id`, `action` (`provide`, `replace`, or `disable`), and an optional `priority`. Both `provide` and `replace` require an `asset` soft object path within the mod package.
- `patches`: each entry carries `id`, `anchor`, and one effect. Use `actorClass` to spawn an Actor. Version 2 also accepts `componentClass` to attach a scene component at a host-approved attachment point, or `dataId` and `dataAsset` to register a cooked data asset. Optional fields include `conflictKey`, `required`, and an `after` list of Patch IDs on the same anchor. Version 2 additionally accepts `requiresServices` for declared service dependencies and `waitSeconds` (greater than 0 and at most 3600 seconds) for an optional Patch's first anchor.
- `provides` (version 2): each entry carries a service `id`, `typeId`, and `version`, with optional `signature`, `permission`, and `patch`. A Patch-backed service binds to its spawned Actor, while services registered via callbacks must match their declared offers.
- `incompatible` and `requiredGrants` (version 2): `incompatible` lists conflicting `modId` values, and `requiredGrants` lists capability `id` values required before mounting.

In a Mod instance's **On Mod Register** event, call **Register Mod Extension** with the generated ID. An observer takes the SDK's scalar type, a modifier takes and returns that scalar type, and a cancellation callback takes that scalar type and returns a Bool. Because the registration node accepts a Float cancellation value, choose a value that is exactly representable. `Immediate` delivers events synchronously, whereas `NextTick` copies the scalar into a bounded World queue. Use the returned token to unsubscribe; when the host enables immediate unsubscription, remaining calls to the removed listener are skipped during the current publish. A provider registers its World service during **On Mod Register** via **Provide Mod Service** or the C++ `Provide` method, supplying a service object that implements the host's generated World interface, the interface `id` and `serviceSignature` from the SDK type contract, and the service version. Consumers can acquire a typed reference during **On Mod Bind** using the SDK's generated **Acquire Service** node.

Reflected value payloads copy public scalar fields and supported nested structs. Blueprint callbacks in the independent authoring project accept the SDK value struct named after the extension ID. Subscribe Blueprint handlers during **On Mod Register**. A struct modifier returns the same struct type, and a struct cancellation handler returns the complete cancellation result. UObject callbacks receive `FModPayloadObject` and read a read-only view via the generated `ProjectPayload_<View>` node; the view expires when the callback returns.

### Independent native callbacks

Include the SDK's `ModExtensionABI.h` and `<ProjectName>.modextensionsabi.h`, and export `UMF_RegisterExtensionsV1` using `UMF_EXTENSION_EXPORT` and `UMF_EXTENSION_CALL`. Verify the host API version and struct size before registering the exact ID and signature from the generated header. Declare the same contracts in the package's schema 2 extension manifest. Call game APIs through the generated host function tables. The host owns UObjects and UE C++ classes.

The publisher must ship Pak releases and authorize native execution. Only approved system imports are supported. The service owns compilation, linking and macOS library signing.

- The entry point runs on the game thread once per World, and the host assigns a session and an owned registration token. An optional `Close` callback runs after in-flight calls drain and before the shared library reference is released. The library must quiesce any work it started before `Close` returns.
- Input, output, object, and continuation tokens are valid only for the duration of the current callback. `Wrap` invokes `Next` once with the exact generated size. Both `Replace` and `Wrap` return `UMF_ExtensionWrite` along with the complete result. When permitted, `Pre` may return `UMF_ExtensionStop` with a cancellation result.
- Struct wire fields use the compact little-endian layout defined in the generated C header, with Booleans occupying one byte and object values represented as opaque 64-bit handles. Callbacks can connect to the generated client API via `FindHostQuery` and invoke read-only methods using `ObjectContext` and the handle.
