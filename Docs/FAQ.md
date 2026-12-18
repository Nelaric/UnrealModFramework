<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](FAQ.zh-CN.md)

# Frequently asked questions

[Documentation](README.md) · [Game quick start](GettingStarted/GameDeveloper.md) · [First Mod](GettingStarted/ModAuthor.md) · [Troubleshooting](Troubleshooting.md)

## Choosing UMF

### Can I add Mods to any shipped UE game?

No. The game needs integrated host bindings, supported extension points and a loading policy. Ask the game team which release supports Mods and where to obtain its SDK. Players only need the game and approved packages.

### How does UMF relate to a UE plugin?

The game installs UE plugins at build time. UMF turns selected declarations into a game SDK, provides author tools and admits packages at runtime. Mod authors distribute `.mod` archives. The game decides how players can install them.

### Can I work entirely in Blueprints?

A Mod author can use a Blueprint project with the matching prebuilt SDK, published parents and platform cooking support. The game team needs a C++ host build and matching runtime types. Game designers can then publish graph-based APIs, Hooks and Events.

### Which platforms are supported?

Choose the framework archive for your build machine, the author SDK for your Editor and the content package for the player's game target. These may differ. Check the [matrix and limits](Compatibility.md) and the game's qualified combinations.

## Making a Mod

### Do I need game source, Visual Studio or a separate WASI SDK?

The public game SDK is sufficient for the tutorial. Its WASM compiler builds the guest code on the author's machine. Additional UE builds and target cooks may require platform tools. A publisher assembling the SDK must provide or provision the appropriate compiler.

### Should I use an API, Hook or Event?

Call an API to request a published operation such as reading the score. Use a Hook to participate in the execution of a method such as changing the score. Subscribe to an Event when the game explicitly announces a fact. Only enabled stages and authorized operations are available. [API guide](API/README.md)

### Why does the SDK use names like UObject or Native?

In WASM these are SDK types, file paths and namespaces. They give C++ authors familiar syntax. You cannot dereference engine pointers, load an OS library or call arbitrary UE methods. Use published methods and approved aliases. [Migration](Migration.md)

### Do I need Extensions.json?

Generated overrides supply their callback contracts automatically. Add the file for manual subscriptions, dependencies, services, content slots, Patches, incompatibilities or grant requirements. [Declaration examples](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#declare-and-bind-extensions)

### Can one package contain both C++ and Blueprints?

Yes. Each concrete extension directly inherits a published SDK parent. Multiple implementations can share a parent. Adding even one Blueprint makes the entire archive target-specific and subject to cooked-content approval.

### Can I replace a game asset by giving mine the same filename?

No. Author assets move from `/Game/` to a GUID-based package root. Use a game-defined content slot, Patch or explicit game operation. [Asset paths](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#assets-and-identity)

## Playing and sharing

### Why was my Mod rejected when the version matched?

The game also checks identity, contract, dependencies, target, digest and permissions. `Untrusted` may indicate an unapproved digest or a missing grant. [Trust policy](Security.md) · [Loader diagnostics](Troubleshooting.md#loading)

### Does directory watching provide hot reload?

Active sessions pin their package set. Changes can wait for a new session, and a conflicting mounted revision may need a fresh process. Restart when checking replacements.

### Will multiplayer and saves work automatically?

The game must integrate the handshake, enforce the same approved gameplay plan and migrate saved data. Follow its compatibility policy before changing an active Mod set. [Game integration](GameDeveloperGuide.md#persistence-and-multiplayer)
