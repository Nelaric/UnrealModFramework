<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Architecture.zh-CN.md)

# Architecture

UnrealModFramework is a reusable plugin for games that intentionally expose mod capabilities. It supplies the mechanisms for declaring exports, authoring mods, admitting packages and applying extensions. The game defines which gameplay can change, what to expose, and who has permission to use it. Prefer shared conventions. Introduce game-specific configuration only when a convention cannot express the required policy.

## Component boundaries

| Component | Responsibility |
| --- | --- |
| ModRuntime runtime | `ModLoader` owns process-level admission, mounts and package lifetimes. `ModAPI` owns scoped bindings and World extension plans. `ExportMetadata` defines export declarations and options. `HAL` supplies platform directory notifications. |
| ModRuntime editor integration | `BlueprintIntegration` lets game developers declare and connect Blueprint exports. `ExportCodeGenerator` exposes saved exports to the build. `ModRuntimeEditor` provides host-side SDK build and cook inspection operations. |
| Native tools | MHT defines and validates the exported contract. MST supports the host source build. MBT builds and verifies UE targets. MDT assembles and verifies the game SDK and the authoring editor. [Tools](Tools.md) |
| Game SDK | Shares the public contract, supported types and reflection identities across the game and independent authoring project. Its host and author variants are built for their respective targets. |
| ModDevelopmentSDKEditor | Runs in the authoring project. It uses the game SDK and submits assets, declarations and permitted source to the publisher's build service. |
| Publisher build service | Produces target-specific content and permitted native binaries against the matching game release. It publishes one signed package with a shared logical Mod identity. [Mod packaging](ModPackaging.md) |

The game depends on ModRuntime. Game-specific behavior and private types stay in the game, and exported behavior is compiled with its owning modules. Runtime modules depend only on Runtime-compatible components. The independently built authoring editor depends on the public SDK and versioned protocols at its boundaries. It can run with an author kit and the matching UE Editor without the host game source or the framework checkout.

## Fixed decisions

- Use explicit gameplay connections. An API needs a provider, a Hook needs a real execution point, and an Event needs an explicit publisher. Gameplay replacement uses game-defined content IDs and Patch anchors. Arbitrary interception of game functions and file-path priority overrides are outside the framework's scope.
- Determine type projections, supported signatures, ownership representations and links between the game and SDK at build time. Reject unsupported or ambiguous exports during the build. Runtime operations use the generated typed contract and check live scope, grants and objects. UE reflection and Blueprint overrides retain their declared semantics.
- Distribute a matching SDK bundle as a unit. Keep public module names, `/Script` identities and package roots stable across the host and author variants. Retain or migrate published identities deliberately.
- Keep packaging, simulation and trust policy independent. Changing the distribution or content backend must preserve the public declaration, Mod identity and callback contracts. Use one explicit World plan before gameplay starts. Games own gameplay admission, replication, save migration and recovery from game-specific side effects.
- Route independent native callbacks through the versioned C ABI. Use separate processes when a change requires replacing a loaded native revision or conflicting engine identities. [Public behavior](Contracts.md)

## Future design and release gates

A local preview may implement only the behavior supplied by the game's authoring host. Cross-process preview would require a versioned transport and cooked asset handoff. A packaged run in the target game is the release check. General-purpose preview, broader type projections, worker-thread gameplay calls, dynamic UE reflection or Global Shader registration and native hot replacement have no current compatibility commitment. A future Global service scope remains GameInstance-local. A future server-player binding should be recreated in the destination World from stable player identity and serializable state.

Qualify a release on its actual engine build, game, architecture, configuration, content backend and renderer. Verify mounting, asset discovery and loading, material rendering and teardown for each claimed configuration. Qualify native calls and multiplayer or save behavior separately. Link and cook checks cover their own stages of this process. [Release targets](ModPackaging.md)
