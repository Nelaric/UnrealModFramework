<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](FAQ.zh-CN.md)

# Frequently asked questions

[Documentation](README.md) · [Game quick start](GettingStarted/GameDeveloper.md) · [First Mod](GettingStarted/ModAuthor.md) · [Troubleshooting](Troubleshooting.md)

## Choosing UMF

### Can I add Mods to any shipped UE game?

No. The game itself has to integrate host bindings, expose extension points, and define a loading policy. Check with the game's developers to see which builds support Mods and where to download the SDK. As a player, you only need the game and approved `.mod` packages.

### How does UMF relate to a UE plugin?

The game team installs UMF as UE plugins at build time. From there, UMF turns selected declarations into a game SDK, supplies authoring tools, and handles package admission at runtime. Mod authors ship `.mod` archives, and each game controls how players install them.

### Can I work entirely in Blueprints?

Mod authors can, as long as they have a Blueprint project, the matching prebuilt SDK, published behavior parents, and cooking support for the target platform. On the game side, the team still needs a C++ host build and matching runtime types; once that's in place, designers can expose Blueprint-based APIs, Hooks, and Events.

### Which platforms are supported?

Pick the framework archive for your build machine, the author SDK for your Editor, and the content package for the player's target platform—all three can be different. See the [compatibility matrix and limits](Compatibility.md) and check which combinations the game officially qualifies.

## Making a Mod

### Do I need game source, Visual Studio, or a separate WASI SDK?

Not for the tutorial—the public game SDK has what you need, including the WASM compiler that builds guest code locally. Extra UE builds or target cooks may still need platform toolchains. Whoever assembles the SDK is responsible for bundling or provisioning the right compiler.

### Should I use an API, Hook, or Event?

Call an **API** when you want to ask the game to do something (like reading a score). Use a **Hook** to step into the execution of a method (like modifying how scores change). Subscribe to an **Event** when the game explicitly broadcasts that something happened. You can only use enabled stages and operations you are authorized for. See the [API guide](API/README.md).

### Why does the SDK use names like UObject or Native?

In WASM mods, those are just SDK types, header paths, and namespaces kept to give C++ authors familiar UE syntax. You cannot dereference raw engine pointers, load OS libraries, or call arbitrary UE functions—stick to published methods and approved aliases. See [Migration](Migration.md).

### Do I need Extensions.json?

Not for basic generated overrides, which supply their callback contracts automatically. You only need `Extensions.json` when adding manual subscriptions, dependencies, services, content slots, Patches, incompatibilities, or grant requirements. See [Declaration examples](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#declare-and-bind-extensions).

### Can one package contain both C++ and Blueprints?

Yes. Each concrete extension directly subclasses a published SDK parent, and multiple implementations can share the same parent. Keep in mind that adding even one Blueprint ties the whole archive to a specific target platform and subjects it to cooked-content approval.

### Can I replace a game asset by giving mine the same filename?

No. Author assets are relocated from `/Game/` to a GUID-based package root, so matching filenames won't shadow game assets. Use a game-defined content slot, a World Patch, or an explicit game API instead. See [Asset paths](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#assets-and-identity).

## Playing and sharing

### Why was my Mod rejected when the version matched?

Version is only one check—the game also validates identity, contract, dependencies, target platform, archive digest, and permissions. An `Untrusted` status usually points to an unapproved digest or a missing grant. See [Trust policy](Security.md) and [Loader diagnostics](Troubleshooting.md#loading).

### Does directory watching provide hot reload?

Not really. An active session pins its package set, so file changes may not take effect until a new session starts—and replacing an already-mounted revision can require a full process restart. Restart the game whenever you are testing a replacement build.

### Will multiplayer and saves work automatically?

No. The game has to hook up the multiplayer handshake, enforce that peers share the same approved gameplay plan, and handle save-data migration. Check the game's compatibility policy before changing your active Mods on an existing save. See [Game integration](GameDeveloperGuide.md#persistence-and-multiplayer).
