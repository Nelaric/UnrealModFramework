<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Design.zh-CN.md)

# Framework design

UnrealModFramework gives Unreal Engine games explicit mod capabilities. The framework supplies export, authoring, package admission and extension mechanisms. The game defines what a mod may change and decides when that change affects gameplay. Use shared conventions first and add game-specific configuration where a convention cannot express the policy. Arbitrary interception of game functions and gameplay replacement by file-path priority are outside the framework's scope.

[Documentation](README.md) · [Glossary](Glossary.md) · [Security](Security.md) · [Development](Development.md)

[Components](#components-and-public-boundaries) · [Lifetime](#prepare-a-world-and-manage-its-lifetime) · [Dispatch](#dispatch-hooks-and-events) · [Content](#resolve-content-services-and-world-patches) · [Execution](#program-admission-and-mixed-dispatch) · [Networking and saves](#admit-multiplayer-peers-and-restore-saves)

```mermaid
flowchart LR
  Game[Game exports] --> Tool[UHT and ModTool]
  Tool --> Host[Game bindings]
  Tool --> SDK[Author SDK]
  SDK --> Project[Mod project] --> Archive[.mod]
  Archive --> Loader[ModLoader]
  Loader --> Env[ModEnv]
  Env --> BP[ModBP]
  Env --> WASM[ModWASM]
  Env --> API[ModAPI] --> Host
```

## Components and public boundaries

| Component | Responsibility |
| --- | --- |
| ModFramework | `ModLoader` holds archives and mounts. `ModEnv` manages sessions, World plans, executors and callback order. `ModWASM` and `ModBP` execute their SDK implementations. `ModAPI` owns game exports, object bindings and call authorization. `ExportMetadata` defines the export contract. `HAL` supplies directory notifications. |
| ModExtensions_Distribution (optional) | `ModDistribution` owns sessions, provider registration and HTTP access. Separate modules integrate Steam, mod.io and Nexus. `ModManagement` handles installation, import, updates, profiles and multiplayer acquisition. `ModPublishing` handles online publication. `ModDistributionEditor` registers the settings page. |
| Host Editor and tools | `BlueprintIntegration` provides the export UI. `ExportCodeGenerator` supplies saved metadata. `ModFrameworkEditor` invokes ModTool. Its `header`, `source`, `build` and `sdk` groups resolve declarations, process Hooks, verify host builds and produce SDKs. |
| Game SDK | Host and author variants share contract identities. `GameExport` provides UE projections. A separate wasm32 projection supplies guest headers and registration metadata. |
| `DevelopmentEditor` | Runs packaging in the author project. It belongs to the toolbar's combined plugin or the separate `ModDevelopmentSDKEditor` plugin in a versioned release. |
| Local packaging | SDK C++ becomes one `Code/Main.wasm`. Blueprints and other assets cook for one target. Both payloads can share an archive. |

The extension depends on the framework. Without it, `ModLoader` uses its own startup and directory watch settings. The extension supplies selected paths and policy through `StartupPackageSource()` and respects an existing game binding. Even an empty result replaces the local scan, avoiding a second discovery pass.

The game depends on ModFramework. Game-specific behavior and private types stay in the game and exports compile with their owning modules. Runtime modules depend on Runtime-compatible components. The authoring environment uses the public SDK and versioned protocols and runs independently of the game's source.

Define projections, supported signatures, ownership and host connections at build time. Reject ambiguous or unsupported exports in the build. Runtime checks apply the published contract to live objects, scopes and grants. Preserve the declared UE reflection and Blueprint override semantics. Keep published module names, `/Script` identities, Mod IDs and package roots stable or migrate them explicitly. Distribute the matching SDK as a unit. Keep packaging and content backend changes compatible with the public declarations and callbacks.

### SDK generation

```mermaid
sequenceDiagram
    participant E as Game Editor
    participant T as ModTool
    participant U as UBT / UHT
    participant A as Author SDK
    E->>T: build-author-sdk
    T->>U: Prepare target contracts
    U-->>T: Declarations and generated artifacts
    T->>T: Validate and snapshot inputs
    T->>U: Build author plugin
    U-->>T: Editor binaries
    T->>A: Publish resources and Manifest.json
    T-->>E: AuthorResult.json
```

The toolbar assembles an authoring plugin. A versioned bundle also carries a distinct host variant. A verified link establishes build identity. It cannot demonstrate callback behavior in a running game. [SDK and release artifacts](Reference/Tools.md)

The Editor builds the game SDK at `Saved/ModTools/DevelopmentSDK/<platform>/<plugin-name>` from a snapshot of the validated public artifacts. The required compiler, contract and ABI checks and the final cancellation check precede the atomic write of the SDK's `Manifest.json`. A failed rebuild restores the preceding SDK files in the same plugin directory. If the process was interrupted, the next build completes recovery.

The generated game SDK defines the IDs, types, signatures and capabilities of a specific game release. The framework's API reference describes the public integration entry points. [API reference](API/README.md)

## Prepare a World and manage its lifetime

```mermaid
stateDiagram-v2
    [*] --> New
    New --> Preparing: Prepare
    Preparing --> Ready: Publish
    Preparing --> Draining: Failure or Stop
    Ready --> Draining: Failure or Stop
    New --> Draining: Stop
    Draining --> Closed: Dispatch drained
    Closed --> [*]
```

These are **World** phases. The process owns mounts and each GameInstance owns a separate session. Failure details survive teardown. A failed ready notification can move a published plan into draining.

| Lifetime | Owns |
| --- | --- |
| Process | Admitted archives and mount identities. Only one revision may claim a mounted Mod ID or cooked package root. PIE sessions in the same process share mounts. |
| GameInstance session | The selected package set, capability restrictions and persistent Mod instances. Load callbacks run after admission and host initialization. Each World borrows the session until its callbacks drain. |
| World | The plan, callbacks, content decisions, services and Patch effects. Each World has its own readiness, permissions and handles. |
| Local player or object | Player bindings follow the local player and World. Object bindings are valid for their owning scope and live target. Additional player policy belongs to the game. |

In standalone play the default `OnWorldBeginPlay` path calls `Prepare` when the World is new, a GameInstance exists and automatic preparation is enabled. `OnWorldTickStart` checks ready services and dispatches queued Events. Network or custom admission gates prepare explicitly. Register content slots, initial providers and required anchors before preparation.

1. Select packages and open or reuse the GameInstance session. Dependencies precede consumers. Preferred order can rank ready candidates, with stable IDs breaking ties. Missing required dependencies, conflicts and cycles reject the plan.
2. Open the API scope, install definitions, check contracts and run `ValidatePreparation`. Resolve content, plan Patches and run `StageSavedState` before instantiating and registering World implementations.
3. Validate offers, prepare callback snapshots, apply eligible Patches, validate services and bind consumers. Compare any expected gameplay digest, publish the plan and deliver `OnModWorldReady` to WASM lifecycle implementations that declare it. Check the final result before admitting gameplay.

Perform gameplay API calls, extension operations and callbacks on the Game Thread. The game owns provider objects and retains their registrations for as long as they are needed. Revocation, invalid objects or scope teardown invalidate access. Reacquire bindings after a change of World or player context.

On World shutdown, stop admitting calls, drain active dispatch and release framework-owned effects and bindings. The game compensates for gameplay side effects. A departing Mod receives its before-unload notification while its content remains mounted and must release held references. Active leases and UE references can delay unmounting. Start a new session to change the selected set. Resolve incompatible process-level mount identities in a new process.

## Call exported APIs

```mermaid
sequenceDiagram
    participant G as Game
    participant E as ModEnv
    participant W as ModWASM
    participant A as ModAPI
    G->>E: ChangeScore committed
    E->>W: Hook_PostChangeScore
    W->>E: invoke GetScore
    E->>A: Check scope and binding
    A->>G: GetScore
    G-->>A: Value
    A-->>E: Projected result
    E-->>W: Reply bytes
    W-->>E: Callback complete
    E-->>G: Post complete
```

This illustrates the successful path in the [first integration](GettingStarted/GameDeveloper.md). The engine Actor stays in the game process. The guest sees a source binding for the current frame.

An API exposes an explicit provider. Generated calls run synchronously on the game thread. World APIs use registered live objects or the authorized source of a callback. The supported Player example uses local player subsystems. Blueprint instance exports support scalar inputs and scalar or void results. C++ exports can also use the public object inputs and results defined by the SDK.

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

ModTool keeps the SDK parent hierarchy in `GameExport`, rooted at `UModBehavior`. A registered Mod class directly extends one published SDK parent. The same Mod can supply several C++ and Blueprint siblings for one parent. Each concrete class has its own identity, state and registrations. This restriction applies only to registered extensions. Mod helper classes and private variables keep their usual semantics.

Blueprints use UE compilation, Cook and reflected `ExecuteX()` entries. The game checks the actual direct parent against the SDK catalog. Member calls borrow the active source or use a host-issued binding. Bound delegates observe their designated source. **Next Mod Hook** continues the current On wrapper with its original input. A projected Blueprint parent restricts inherited game callbacks to compatible sources.

## Resolve content, services and World Patches

- **Content.** The game defines slots, logical IDs, accepted asset types and allowed actions. A Mod may provide, replace or disable an entry. A valid explicit winner takes precedence. Otherwise the highest priority wins and the base game is the fallback. Tied top Mod candidates fail resolution. A winning disable suppresses the entry. Resolve at the gameplay decision point and observe UE asset ownership when loading it.
- **Services.** World services match the declared provider, type, signature, version range and grant. Provide them during **On Mod Register** or from the configured Patch Actor. Consumers acquire typed bindings during **On Mod Bind**. Missing, ambiguous or incompatible required services fail preparation. Owner, target or World invalidation expires the binding.
- **World Patches.** A Patch requires a game-defined anchor and grants. It spawns an Actor, attaches a scene component at an approved point or registers a cooked data asset. Plans validate conflicts, dependencies and service requirements. Actor and component effects run on authority. A required unavailable effect fails preparation. A declared wait can defer an eligible optional Patch until the anchor appears. World shutdown removes framework-owned effects.

Block gameplay when the plan fails. Recover from rejected packages, dependencies, missing grants or invalid plans by correcting the input or policy and preparing a new session or World as appropriate. Game side effects require game-specific compensation.

## Program admission and mixed dispatch

```mermaid
flowchart TD
  D[Discovery or explicit input] --> I[Parse and match game and target]
  I --> H[Check hashes and archive approval]
  H --> C[Check selection, grants and contracts]
  C --> A{Cooked content?}
  A -->|Yes| M[Check backend and mount]
  A -->|No| P[Admitted package]
  M --> P
  P --> S[Pin session and prepare executors]
  S --> W[Prepare World]
```

Each step can reject its input. Archive approval, per-Mod grants and the WASM boundary cover different risks. See the [trust rules](Security.md). For content, packaging migrates project `/Game/` paths into a temporary plugin named `Mod_<guid>`. The loader checks the namespace, containers and registry before exposing the packages to gameplay. [Asset identity](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#assets-and-identity)

The game decides which download and import channels players can use and when to enable each Mod. After a download, the game passes a local file path, read-only bytes or a seekable input stream to `ModLoader`. All three inputs share archive parsing, integrity checks, compatibility rules and loading policy. The downloader runs on the game side. The Mod receives no network or file system imports from it.

A WASM-only package can span the six target tuples when the game, SDK and executor are compatible. Its manifest omits `target` and its index contains only the manifest digest and `Code/Main.wasm` descriptor. A package with Blueprints or other UE assets declares one `target` with the platform, architecture, cook platform, UE version and container backend. Its index lists the containers directly under `Content/` in `entries`.

Publish each target as a separate file with the same Mod ID and version. The game selects the download for the player's platform and architecture. The loader rejects an incompatible package before reading its WASM payload. It checks the digests and admission policy before mapping the containers to the UE plugin's content root.

`UMFMOD v7` identifies Mods by persistent GUID. Inventory inspection and loading use the same parser. Inspection reads metadata and hashes the file without mounting containers, writing the content cache or activating executors. A game can select installed revisions through `ModManagement` or supply package data itself.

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

[ModWasmProtocol.h](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModWASM/Public/ModWasmProtocol.h) defines the v1 wire contract. Guest imports are `umf.v1.invoke` and `umf.v1.next`. Frames use little-endian offsets and lengths, opaque 64-bit instance identities and at most 1 MiB per transfer including framing. The host validates module shape and the declared operation table. Unshared wasm32 memory is limited to 1024 pages (64 MiB). Treat these as implementation limits when reviewing ABI changes.

Rebuild legacy native packages and move formerly nested extension implementations directly onto their SDK parents. Blueprint code still runs in UE. Restricting generated calls does not establish isolation of all engine entry points, cooked asset loading or resource consumption. Apply the game's package admission policy to those risks.

Mod-local class descriptors bind member pointers to the original C++ fields and methods. Reflected fields have one store. The archive codec traverses declared Mod fields, skips transient values, and writes scalar and UTF-8 string values under stable field names. Strong and weak Mod references have local lifetimes, and cycle collection visits reflected strong links. Game object queries resolve SDK descriptors and policy-approved handles. A separate host lease can keep an approved game object alive until release or World shutdown.

World readiness follows successful registration, service binding and publication of the gameplay plan. Stop admission, drain calls and revoke subscriptions and handles before destroying World instances. End the GameInstance session after all Worlds have drained, then release the package leases.

## Admit multiplayer peers and restore saves

The game integrates the Game Thread handshake into its connection flow. At login the server checks admitted Mod releases, generated contracts and base release. Before entering gameplay, the client verifies the map and server gameplay plan on the pending connection, then acknowledges its local ready plan. The server gates join on that acknowledgment. The login digest includes the base release and compatibility digest, generated contracts, and each selected Mod’s GUID, version, release ID and compatibility value. Without a gameplay release mapping, the loader uses `<ModId>-<version>` for both release fields. Enforce exact archive identity separately through loader policy. Compatible targets with different registries use a publisher-approved common base compatibility digest. An explicit gameplay release mapping can identify equivalent artifacts. The game owns identity, replication, travel, reconnection and additional admission policy.

Store release and schema identities, Mod-owned data blocks and stable logical or persistent references. The game's save policy approves old releases, validates or rewrites references and supplies sequential migrations. Admit the save before applying World effects. Missing required Mods or incompatible data block loading. Carry forward missing optional Mod blocks when applicable. Migrate a copy, validate it and publish to a new slot.

## Future design and release gates

Cross-process preview would need a versioned transport and cooked asset handoff. General preview, wider type projections, worker-thread gameplay calls, dynamic UE reflection or Global Shader registration and native hot replacement have no current compatibility guarantee. A future Global service would remain GameInstance-local. A server-player binding across travel would need reconstruction from stable identity and serializable state in the destination World.

Qualify each claimed engine build, game version, architecture, build configuration, content backend and renderer with an actual packaged game. Verify mount, asset discovery and loading, material rendering and teardown. Qualify WASM and Blueprint callbacks, multiplayer and save behavior separately.
