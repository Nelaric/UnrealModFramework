<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Design.zh-CN.md)

# Framework design

UnrealModFramework gives Unreal Engine games explicit mod capabilities. The framework supplies export, authoring, package admission and extension mechanisms. The game defines what a mod may change and decides when that change affects gameplay. Use shared conventions first and add game-specific configuration where a convention cannot express the policy. Arbitrary interception of game functions and gameplay replacement by file-path priority are outside the framework's scope.

## Components and public boundaries

| Component | Responsibility |
| --- | --- |
| ModRuntime | `ModLoader` holds archives and mounts. `ModEnv` manages sessions, World plans, executors and callback order. `ModWASM` and `ModBP` execute their SDK implementations. `ModAPI` owns game exports, object bindings and call authorization. `ExportMetadata` defines the export contract. `HAL` supplies directory notifications. |
| Host Editor and tools | `BlueprintIntegration` provides the Blueprint export workflow, `ExportCodeGenerator` supplies saved exports for builds, and `ModRuntimeEditor` builds the host SDK. MHT validates and produces the exported contract. MST supports the host source build. MBT builds and verifies UE targets. MDT produces the game SDK and authoring editor. |
| Game SDK | Carries public declarations, supported projections, ABI and reflection identities. The host and author variants share those identities and build for their own targets. |
| ModDevelopmentSDKEditor | Runs in an independent author project with the game's SDK and matching UE Editor. Authors use it to submit assets, declarations and SDK C++ source. |
| Local Mod packaging | The SDK embeds source packages and a relocatable representation for assets, plus one optional `Code/Main.wasm`. The player builds platform-specific resources locally. |

The game depends on ModRuntime. Game-specific behavior and private types stay in the game and exports compile with their owning modules. Runtime modules depend on Runtime-compatible components. The authoring environment uses the public SDK and versioned protocols and runs independently of the game's source.

Define projections, supported signatures, ownership and host connections at build time. Reject ambiguous or unsupported exports in the build. Runtime checks apply the published contract to live objects, scopes and grants. Preserve the declared UE reflection and Blueprint override semantics. Keep published module names, `/Script` identities, Mod IDs and package roots stable or migrate them explicitly. Distribute the matching SDK as a unit. Keep packaging and content backend changes compatible with the public declarations and callbacks.

The Editor builds the game SDK at `Saved/ModTools/DevelopmentSDK/<platform>/<plugin-name>` from a snapshot of the validated public artifacts. The required compiler, contract and ABI checks and the final cancellation check precede the atomic write of the SDK's `Manifest.json`. A failed rebuild restores the preceding SDK files in the same plugin directory. If the process was interrupted, the next build completes recovery.

The generated game SDK defines the IDs, types, signatures and capabilities of a specific game release. The framework's API reference describes the public integration entry points. [API reference](API/README.md)

## Prepare a World and manage its lifetime

| Lifetime | Owns |
| --- | --- |
| Process | Admitted archives and mount identities. Only one revision may claim a mounted Mod ID or cooked package root. PIE sessions in the same process share mounts. |
| GameInstance session | The selected package set, capability restrictions and persistent Mod instances. Load callbacks run after admission and host initialization. Each World borrows the session until its callbacks drain. |
| World | The plan, callbacks, content decisions, services and Patch effects. Each World has its own readiness, permissions and handles. |
| Local player or object | Player bindings follow the local player and World. Object bindings are valid for their owning scope and live target. Additional player policy belongs to the game. |

Declare content slots and Patch anchors and set any admission, permission, save or gameplay checks before preparing the World. Once admitted, Mods can use the host's published capabilities by default. The game can supply exact per-Mod grants in its load or World policy to limit that access. Dependencies precede consumers, with Mod ID breaking ties. Missing required dependencies, conflicting selections and cycles fail preparation. Preparation registers extensions and service offers, applies eligible Patches and runs binding callbacks before the game can open gameplay on the ready plan. Mount notifications report package results separately. A standalone gameplay World can prepare on its first gameplay tick. A game with its own admission gate prepares explicitly and handles failure at that gate.

Perform gameplay API calls, extension operations and callbacks on the Game Thread. The game owns provider objects and retains their registrations for as long as they are needed. Revocation, invalid objects or scope teardown invalidate access. Reacquire bindings after a change of World or player context.

On World shutdown, stop admitting calls, drain active dispatch and release framework-owned effects and bindings. The game compensates for gameplay side effects. A departing Mod receives its before-unload notification while its content remains mounted and must release held references. Active leases and UE references can delay unmounting. Start a new session to change the selected set. Resolve incompatible process-level mount identities in a new process.

## Call exported APIs

An API exposes an explicit provider. Generated calls run synchronously on the game thread. World APIs use registered live objects. The supported Player example uses local player subsystems. Blueprint instance exports support scalar inputs and scalar or void results. C++ exports can also use the public object inputs and results defined by the SDK.

Match the scope, signature, type and any applicable grant restrictions. A binding exposes its published view. A host export can explicitly publish the wider `FullView` surface. Treat values and object references according to their generated projection. Check invocation success before consuming outputs. Wrong thread, denied grants, unavailable objects, expired bindings and mismatched signatures report invocation failure. Each API defines any business failure through its supported parameters and return value. Side effects may already have taken place when a call fails.

Keep a former name only if signature and policy remain compatible. A breaking change to signature, projection, ownership, permissions, thread or behavior needs a new major contract version, a new ID or an explicit compatible adapter. Rebuild the SDK and host together. Verify Cook, networking and save compatibility separately.

## Dispatch Hooks and Events

A Hook extends a real operation. In the absence of an override, the original operation runs. An Event explicitly publishes a fact. Both are World-scoped. On a client, an authority-only Hook calls the original operation without dispatching Mod callbacks, and an authority-only Event rejects publication. An Event must declare a publish permission to accept Mod publishers. A custom grant policy can restrict which Mods publish it.

| Hook stage | Guarantee and requirement |
| --- | --- |
| `Pre` | Observe inputs. Enabled operations can modify inputs or cancel with a valid result, subject to applicable grant restrictions. Cancellation skips `On` and `Post`. |
| `On` | Run the original operation or the approved replacement. Each permitted wrapper must invoke its continuation exactly once within the callback. |
| `Post` | Observe a successful result. Modification requires a declared operation and is subject to applicable grant restrictions. A failure can occur after the core operation commits. Check both status and commit state. |

C++ automatic Hooks open all three stages by default and can grant input modification, cancellation and replacement. The host can disable each stage. A Blueprint Hook defaults to `Post` observation. Unsupported operation or payload combinations fail validation. Same-source, same-channel Hook re-entry is rejected. Each dispatch uses a stable subscription snapshot. Within a stage, declared before/after constraints take priority, followed by ascending priority and stable Mod and handler IDs. Cycles and competing replacements fail validation.

`Immediate` Events dispatch synchronously. `NextTick` Events queue a delivery for a World tick and return an error when the queue is full. Use a ready World and live source. A queued delivery may be discarded if the source or payload expires or the World shuts down. Delivery order is deterministic. Unsubscription normally applies after the current dispatch. An immediate-unsubscription policy can skip the removed listener during the dispatch. A listener error is reported and delivery continues to other valid listeners. Recursive publication in one channel is rejected.

Extensions accept supported scalars, reflected value projections and World object projections. Value projections expose declared fields. Object views are read-only and expire when the callback returns. Use the SDK's compatible payload and operation combination.

### Blueprint behavior classes

MDT keeps the SDK parent hierarchy in `GameExport`, rooted at `UModBehavior`. A registered Mod class directly extends one published SDK parent. The same Mod can supply several C++ and Blueprint siblings for one parent. Each concrete class has its own identity, state and registrations. This restriction applies only to registered extensions. Mod helper classes and private variables keep their usual semantics.

Blueprints use UE compilation, portable class serialization and reflected `ExecuteX()` entries. The game checks the actual direct parent against the SDK catalog. Member calls borrow the active source or use a host-issued binding. Bound delegates observe their designated source. **Next Mod Hook** continues the current On wrapper with its original input. A projected Blueprint parent restricts inherited game callbacks to compatible sources.

## Resolve content, services and World Patches

- **Content.** The game defines slots, logical IDs, accepted asset types and allowed actions. A Mod may provide, replace or disable an entry. A valid explicit winner takes precedence. Otherwise the highest priority wins and the base game is the fallback. Tied top Mod candidates fail resolution. A winning disable suppresses the entry. Resolve at the gameplay decision point and observe UE asset ownership when loading it.
- **Services.** World services match the declared provider, type, signature, version range and grant. Provide them during **On Mod Register** or from the configured Patch Actor. Consumers acquire typed bindings during **On Mod Bind**. Missing, ambiguous or incompatible required services fail preparation. Owner, target or World invalidation expires the binding.
- **World Patches.** A Patch requires a game-defined anchor and grants. It spawns an Actor, attaches a scene component at an approved point or registers a cooked data asset. Plans validate conflicts, dependencies and service requirements. Actor and component effects run on authority. A required unavailable effect fails preparation. A declared wait can defer an eligible optional Patch until the anchor appears. World shutdown removes framework-owned effects.

Block gameplay when the plan fails. Recover from rejected packages, dependencies, missing grants or invalid plans by correcting the input or policy and preparing a new session or World as appropriate. Game side effects require game-specific compensation.

## Program admission and mixed dispatch

The game decides which download and import channels players can use and when to enable each Mod. After a download, the game passes a local file path, read-only bytes or a seekable input stream to `ModLoader`. All three inputs share archive parsing, integrity checks, compatibility rules and loading policy. The downloader runs on the game side. The Mod receives no network or file system imports from it.

A WASM-only package uses `UMFMOD v7`. The loader can still read existing single-target v7 archives. New packages with UE assets use v8. The manifest carries `portableContent` with the content version and the host contract digest. The index describes `Content/SourceContent.bin` (L0) and `Content/PortableContent.bin` (L1) in that order. A mixed package also includes one shared WASM module.

The host exports engine versions, custom serializers, field layouts, script object identities, asset catalogs, rendering descriptors and platform profiles during SDK generation. The SDK verifies the contract file and compiles the asset graph in its migrated GUID namespace. L1 uses symbolic object references, name fixups and resource slots. The complete L0 source inventory is part of the distributed file. Publish only assets whose source may be shared.

After admission the preparation worker decodes the graph, specializes the resources and links each package for the actual game. `ModContentCache` stores authenticated resource, package and container records below `Saved/Mods/DerivedData/`. The final L2 artifact stays local. The game thread mounts the completed Pak or Pak and IoStore pair through `ModLoader`. UE retains native package loading, class linking and script execution. A failed asset blocks the entire Mod, including any WASM program.

Portable writers target the UE 5.6 serialization contract and require the matching installed build. The five target profiles are Windows and Linux x86_64, plus macOS, iOS and Android ARM64. Profiles describe intended output. Asset adapters and runtime capabilities still require per-target validation. A game demanding a publisher-signed Pak cannot accept an unsigned locally generated container.

Both wire versions use the persistent GUID for Mod identity. Inventory inspection parses and hashes each file without staging assets or activating executors. Games can select revisions through `ModManagement` or provide package data directly.

### ModEnv and executors

`ModEnv` installs the package admission callback and game bridges at startup. Each GameInstance pins its selected packages before opening an environment for each Mod with executable entries. The host checks each implementation's SDK parent, scope, channel, signature, stage and grants. The executors reconcile their actual entries with the admitted declarations. A missing backend or failed activation rejects the plan. Teardown unwinds activated scopes in reverse order while the package is still pinned.

| Stage | Owner and responsibilities |
| --- | --- |
| Admission | `ModLoader` parses the archive and records its declarations. `ModEnv` checks game contracts and asks `ModWASM` about the ABI and import namespace before mounting. |
| Sessions and dispatch | `ModEnv` owns GameInstance sessions, World instances and service registration. It orders callbacks and manages subscriptions, nested calls and teardown. |
| WASM execution | `ModWASM` owns the Wasmtime engine, Pulley configuration, linear memory, imports and byte protocol. It decodes the action byte into continue, replace or cancel and returns the projected value separately. |
| Blueprint execution | `ModBP` resolves SDK parents, creates receivers and invokes registered callbacks through UE. The host uses the executor interface to access the active receiver and continuation. |
| Game access | `ModEnv` verifies the active instance and scope. `ModAPI` checks export signatures, object bindings, permissions and mutability. A service call enters and leaves the host dispatch scope through `IServiceScope`. |

Both executors register a factory with `ModEnv`. The host uses the interfaces in `ModExecutorModules.h`. `ModAPI` can authorize calls without linking an executor or reading internal World state.

The implementation key is `(ModId, ClassId)`. Each session creates one instance per lifecycle implementation. Each World creates one instance per behavior implementation. Both backends register into the same game channels. One matching Event with two subscribed WASM implementations and two subscribed Blueprints reaches four receivers. Unsubscribed classes receive no automatic delivery. Explicit ordering, priority and stable registration keys apply across languages. Each wrapping On frame owns a single continuation. A downstream operation that already ran is never replayed after a wrapper fails.

The game exposes functions and callbacks only. Payloads contain signature-defined values and opaque handles. The host checks the active source, caller, object type, World, player and read-only restrictions on every operation. The package cannot increase those grants. Borrowed references expire with the frame. World references expire on travel. Nested calls restore the outer frame.

Windows, macOS, Linux, iOS and Android hosts share one execution path. Authors distribute standard wasm32 code. The game links the Wasmtime static library for its target architecture. `ModWASM` fixes the compiler target to `pulley64`. Cranelift translates the module to Pulley bytecode and Pulley interprets it. Preparation fails if the engine cannot use Pulley. The host never falls back to native JIT, precompiled code from the package or third-party dynamic libraries. Fuel, stack, memory and call limits apply throughout execution.

Rebuild legacy native packages and move formerly nested extension implementations directly onto their SDK parents. Blueprint code still runs in UE. Restricting generated calls does not establish isolation of all engine entry points, cooked asset loading or resource consumption. Apply the game's package admission policy to those risks.

Mod-local class descriptors bind member pointers to the original C++ fields and methods. Reflected fields have one store. The archive codec traverses declared Mod fields, skips transient values, and writes scalar and UTF-8 string values under stable field names. Strong and weak Mod references have local lifetimes, and cycle collection visits reflected strong links. Game object queries resolve SDK descriptors and policy-approved handles. A separate host lease can keep an approved game object alive until release or World shutdown.

World readiness follows successful registration, service binding and publication of the gameplay plan. Stop admission, drain calls and revoke subscriptions and handles before destroying World instances. End the GameInstance session after all Worlds have drained, then release the package leases.

## Admit multiplayer peers and restore saves

The game integrates the Game Thread handshake into its connection flow. At login the server checks admitted Mod releases, generated contracts and base release. Before entering gameplay, the client verifies the map and server gameplay plan on the pending connection, then acknowledges its local ready plan. The server gates join on that acknowledgment. Compare exact archive identities by default. Compatible targets with different registries use a publisher-approved common base compatibility digest. An explicit gameplay release mapping can identify equivalent artifacts. The game owns identity, replication, travel, reconnection and additional admission policy.

Store release and schema identities, Mod-owned data blocks and stable logical or persistent references. The game's save policy approves old releases, validates or rewrites references and supplies sequential migrations. Admit the save before applying World effects. Missing required Mods or incompatible data block loading. Carry forward missing optional Mod blocks when applicable. Migrate a copy, validate it and publish to a new slot.

## Future design and release gates

Local preview covers behavior supplied by the game's authoring host. A future cross-process preview needs a versioned transport and cooked asset handoff. General-purpose preview, wider type projections, worker-thread gameplay calls, dynamic UE reflection or Global Shader registration and native hot replacement carry no current compatibility commitment. A future Global service scope remains GameInstance-local. A future server-player binding crossing a map change should be rebuilt in the destination World from stable player identity and serializable state.

Qualify each claimed engine build, game version, architecture, build configuration, content backend and renderer with an actual packaged game. Verify mount, asset discovery and loading, material rendering and teardown. Qualify WASM and Blueprint callbacks, multiplayer and save behavior separately.
