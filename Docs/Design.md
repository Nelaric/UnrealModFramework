<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Design.zh-CN.md)

# Framework design

UnrealModFramework gives Unreal Engine games an explicit modding layer. The framework handles exports, authoring, package admission, and extension dispatch, while the game decides what a Mod is allowed to change and when those changes take effect. Shared conventions handle the common cases; game-specific config fills in only when a convention isn't enough. Arbitrary function detouring and path-priority asset overrides are explicitly out of scope.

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
  Env -. optional .-> Lua[ModLua]
  Env --> API[ModAPI] --> Host
```

## Components and public boundaries

| Component | Responsibility |
| --- | --- |
| ModFramework | `ModLoader` parses archives and manages mounts. `ModEnv` owns sessions, World plans, executors, and callback ordering. `ModWASM` and `ModBP` run their respective SDK implementations. `ModAPI` manages game exports, object bindings, and call authorization. `ExportMetadata` defines the export contract, and `HAL` provides directory change notifications. |
| [ModExtensions_Convenience](../UnrealPlugins/ModExtensions_Convenience/README.md) (optional) | The game-side `ModConvenience` runtime module manages asset and object bindings, anchors, data, services, save slots and multiplayer checks. The core plugin and SDK generator have no dependency on it. |
| ModExtensions_Distribution (optional) | `ModDistribution` handles sessions, provider registration, and HTTP access, while separate modules integrate Steam, mod.io, and Nexus. `ModManagement` covers installation, import, updates, profiles, and multiplayer acquisition. `ModPublishing` handles online publishing, and `ModDistributionEditor` registers the settings UI. |
| ModExtensions_Lua (optional) | Provides the Lua executor, script collection and LuaLS declarations for the game SDK. |
| Host Editor and tools | `BlueprintIntegration` provides the export UI, `ExportCodeGenerator` supplies saved metadata, and `ModFrameworkEditor` invokes `ModTool`. Its `header`, `source`, `build`, and `sdk` command groups resolve declarations, transform Hooks, verify host builds, and assemble SDKs. |
| Game SDK | Host and author variants share the same contract identities. `GameExport` supplies UE projections, while a separate wasm32 projection provides guest headers and registration metadata. |
| `DevelopmentEditor` | Drives packaging inside the author project. It ships inside the toolbar's combined plugin or as a separate `ModDevelopmentSDKEditor` plugin in a versioned release. |
| Local packaging | Collects program files for each executor and packages UE assets according to the mode built into the SDK. The resulting `.mod` can combine WASM, Lua and Blueprints. |

The distribution extension depends one-way on `ModFramework`. Without it, `ModLoader` falls back to its own startup scan and directory watcher. When the extension is present, it supplies selected paths and load policy through `StartupPackageSource()` without overwriting an existing game-bound source; even an empty return value replaces the local scan so discovery doesn't run twice.

The game depends on `ModFramework`, keeping game-specific behavior and private types inside the game while compiling exports in their owning modules. Runtime modules depend only on Runtime-compatible pieces. On the authoring side, everything works through the public SDK and versioned protocols, completely independent of the game's source code.

Projections, supported signatures, ownership, and host wiring are nailed down at build time—ambiguous or unsupported exports fail the build rather than slipping through. At runtime, UMF enforces the published contract against live objects, scopes, and grants while preserving UE reflection and Blueprint override behavior. Keep published module names, `/Script` identities, Mod IDs, and package roots stable (or migrate them explicitly), distribute each matching SDK as a single unit, and make sure packaging or content-backend updates stay compatible with published declarations and callbacks.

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

The Editor toolbar builds an authoring plugin, whereas a versioned release bundle also emits a separate host variant. A verified link proves build identity, though it doesn't verify runtime callback behavior in a live game. See [SDK and release artifacts](Reference/Tools.md).

The Editor generates the game SDK under `Saved/ModTools/DevelopmentSDK/<platform>/<plugin-name>` from a snapshot of validated public artifacts. Compiler, contract, ABI, and final cancellation checks all run before `Manifest.json` is written atomically. If a rebuild fails, UMF restores the previous SDK files in that directory; if the process was killed mid-build, the next build finishes recovery.

Each generated SDK defines the IDs, types, signatures, and capabilities for one game release, while the framework API reference covers the public host integration points. See [API reference](API/README.md).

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

The diagram above tracks **World** states. Package mounts live at the process level, and each GameInstance maintains its own session. Failure details remain readable after teardown, and a failing ready-notification can also send an already-published plan into draining.

| Lifetime | Owns |
| --- | --- |
| Process | Admitted archives and mount identities. Only one revision can claim a given Mod ID or cooked package root at a time, and PIE sessions in the same process share mounts. |
| GameInstance session | The selected package set, capability restrictions, and persistent Mod instances. Load callbacks fire once admission and host init finish, and each World borrows the session until its callbacks drain. |
| World | The prepared plan, callbacks, content resolutions, services, and Patch effects—each World tracks its own readiness, permissions, and handles. |
| Local player or object | Player bindings follow their local player and World; object bindings stay valid for their owning scope while the target is alive. Any extra player policy stays in the game. |

In standalone play, `OnWorldBeginPlay` calls `Prepare` automatically when the World is new, a GameInstance exists, and automatic preparation is turned on. `OnWorldTickStart` checks ready services and dispatches queued Events. Multiplayer or custom admission flows should call `Prepare` explicitly, registering core content slots, initial providers and required anchors beforehand. The optional [runtime bindings](GameDeveloperGuide.md#runtime-bindings) can also be created on a ready World.

1. Pick packages and open (or reuse) the GameInstance session. Dependencies load ahead of consumers, preferred ordering ranks ready candidates, and stable IDs break ties. Missing required dependencies, conflicts, or cycles reject the plan.
2. Open the API scope, install definitions, verify contracts, and run `ValidatePreparation`. Resolve content, plan Patches, and run `StageSavedState` before constructing and registering World implementations.
3. Validate service offers, build callback snapshots, apply eligible Patches, verify services, and bind consumers. Check any expected gameplay digest, publish the plan, and fire `OnModWorldReady` for lifecycle implementations that declare it. Check the outcome before letting gameplay proceed.

All gameplay API calls, extension operations, and callbacks run on the Game Thread. The game owns provider objects and holds their registrations for as long as Mods may call them; revocation, object destruction, or scope teardown invalidates access, and bindings must be reacquired after changing Worlds or player context.

When a World shuts down, UMF stops admitting new calls, drains active dispatches, and cleans up framework-owned effects and bindings—any gameplay side effects have to be undone by the game. Unloading Mods receive a before-unload callback while their content is still mounted so they can drop held references; lingering leases or UE references can delay unmounting. Start a new session to change the selected Mod set, or a fresh process if process-level mount identities collide.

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

This trace shows the happy path from the [first integration](GettingStarted/GameDeveloper.md): the engine Actor never leaves the game process, and the WASM guest only sees a scoped source binding for the duration of the callback frame.

An API exposes operations on an explicit provider, running synchronously on the Game Thread. World APIs act on registered live objects or the authorized source of the current callback, while the supported Player path uses local player subsystems. Blueprint instance exports accept scalar inputs and scalar or void outputs; C++ exports can also accept and return SDK-defined public object projections.

Every call must match the expected scope, signature, type, and grant rules. Bindings expose their published view by default, though a host export can opt into exposing the broader `FullView`. Always check invocation status before reading outputs—wrong thread, denied grants, dead objects, expired bindings, and signature mismatches all report failure. Domain-level errors belong in the API's own parameters or return value, and keep in mind that side effects may already have happened before a call reports failure.

Only reuse an old symbol name if its signature and policy remain compatible. Breaking changes to signatures, projections, ownership, permissions, threading, or semantics require bumping the major contract version, assigning a new ID, or adding a compatible adapter. Rebuild the host and SDK together, and verify Cook, networking, and save compatibility separately.

## Dispatch Hooks and Events

A **Hook** wraps a real game operation (when nothing overrides it, the original code runs normally), while an **Event** broadcasts a fact explicitly. Both are World-scoped. On clients, authority-only Hooks run the original operation without firing Mod callbacks, and authority-only Events reject publication. Mods can only publish an Event if it declares a publish permission, and custom grant policies can further limit which Mods get it.

| Hook stage | Guarantee and requirement |
| --- | --- |
| `Pre` | Inspect inputs. When enabled and permitted by grants, handlers can rewrite inputs or cancel the call with a valid return value, skipping `On` and `Post`. |
| `On` | Execute the original operation or an approved replacement. Every permitted wrapper must invoke its continuation exactly once during the callback. |
| `Post` | Observe a successful result. Modifying the result requires an enabled operation and matching grants. Because a failure can still happen after the core operation commits, always check both status and commit state. |

Automatic C++ Hooks open all three stages by default (with support for input edits, cancellation, and replacement), and the host can turn off any stage. Blueprint Hooks default to `Post` observation only. Unsupported operation or payload combinations fail validation, and re-entering the same Hook channel on the same source object is rejected. Each dispatch works off an immutable subscription snapshot: within a stage, explicit before/after constraints run first, followed by ascending priority, then stable Mod and handler IDs. Cycles or competing replacements fail validation.

`Immediate` Events dispatch synchronously, whereas `NextTick` Events enqueue for a World tick and return an error if the queue is full. Both need a ready World and live source; queued deliveries may be dropped if the source or payload expires or the World tears down. Delivery order is deterministic. Unsubscribing normally takes effect after the current dispatch unless an immediate-unsubscription policy skips the removed listener right away. If a listener errors out, UMF reports it and keeps delivering to the remaining listeners. Recursive publishing on the same channel is rejected.

Extensions accept supported scalars, reflected value projections, and World object projections. Value projections expose declared fields, while object views are read-only and expire as soon as the callback returns. Stick to the payload and operation combinations supported by your SDK.

### Blueprint behavior classes

ModTool builds the SDK parent hierarchy inside `GameExport` rooted at `UModBehavior`. Every registered Mod class must inherit directly from one published SDK parent—a single Mod can define multiple sibling C++ and Blueprint subclasses under the same parent, each with its own identity, state, and registrations. This rule only applies to registered extensions; internal Mod helper classes and private variables behave normally.

Blueprints go through standard UE compilation, cooking, and reflected `ExecuteX()` entry points. At load time, the game verifies each class's actual direct parent against the SDK catalog. Member calls borrow the active callback source or use a host-issued binding, bound delegates only watch their assigned source, and **Next Mod Hook** resumes the current `On` wrapper with its original input. Callbacks inherited from a projected Blueprint parent only fire for compatible source objects.

## Resolve content, services and World Patches

The core plan evaluates declarations in `Extensions.json` when it prepares the World.

- **Content.** The game defines slots, logical IDs, allowed asset classes, and permitted actions, and Mods can provide, replace, or disable entries. A valid explicit winner always takes precedence; otherwise the highest-priority candidate wins, with the base game as fallback. Ties at the top among Mod candidates fail resolution, and a winning disable hides the entry. Resolve slots right where gameplay needs the asset and follow normal UE ownership rules once loaded.
- **Services.** World services match by declared provider, type, signature, version range, and grant. Providers register during **On Mod Register** or via a configured Patch Actor, and consumers acquire typed bindings during **On Mod Bind**. Missing, ambiguous, or incompatible required services fail World preparation; bindings expire if the owner, target, or World becomes invalid.
- **World Patches.** Patches rely on game-defined anchors and grants to spawn Actors, attach scene components at approved points, or register cooked data assets. Planning checks conflicts, dependencies, and service requirements, and Actor/component effects execute on authority. Unavailable required effects fail preparation, while an eligible optional Patch configured to wait can defer until its anchor shows up. World teardown cleans up framework-owned effects.

If preparation fails, hold back gameplay. Recover from rejected packages, missing grants, broken dependencies, or invalid plans by fixing the inputs or policy and preparing a fresh session or World. Any game-side side effects require game-specific rollback.

### Dynamic bindings in ModConvenience

When a World is ready, the plugin indexes packages selected for that World. It considers only matching `UMF/` paths with a corresponding entry in `requiredGrants`. The game may bind a member or component earlier or later. Removing an owner or unloading a level releases the associated effects. Changing bindings leaves the session's package selection intact.

Core content decisions take precedence for the same key, including a disabled entry. For directory-based slots the smallest `LoadRank` wins. A tie at that rank or an unusable winner keeps the game's default. The plugin's network manifest includes the catalog in deterministic order so peers can compare it even if their Actors spawn in different orders.


## Program admission and mixed dispatch

```mermaid
flowchart TD
  D[Discovery or explicit input] --> I[Parse and match game and target]
  I --> H[Verify payload hashes and compute archive SHA-256]
  H --> C[Check selection, grants and contracts]
  C --> A{Content mode}
  A -->|Fixed cook| M[Check backend and mount]
  A -->|Portable| B[Build or restore native packages]
  B --> M
  A -->|No assets| P[Admitted package]
  M --> P
  P --> S[Pin session and prepare executors]
  S --> W[Prepare World]
```

UMF accepts community archives by default. Games can filter inputs before loading. Per-Mod grants and the WASM sandbox govern execution separately (see [Trust and permissions](Security.md)). When packaging content, UMF relocates `/Game/` paths into a temporary plugin named `Mod_<guid>`, and the loader validates the namespace, containers, and asset registry before exposing anything to gameplay. See [Asset identity](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#assets-and-identity).

The game controls which download and import channels are open to players and when each Mod is enabled. Once downloaded, the game hands `ModLoader` a file path, read-only byte span, or seekable `FArchive`—all three go through the exact same archive parser, integrity checks, compatibility rules, and load policy. Downloading stays strictly on the game side; Mods never get network or filesystem imports from it.

A program-only archive omits `target`. Its index contains `manifestSha256` and a `programs` array. Each file belongs to an executor. For example, `Wasm` uses `Main.wasm` and `Program.json`, while `Lua` uses source paths relative to `Scripts/Lua/`. For a fixed cook, the manifest declares a single `target` and the index lists its containers in `entries`.

Game developers can enable **启用跨平台 Mod** under **Project Settings → Mod Framework → 实验性** before generating the SDK. This setting defaults to off. A portable SDK binds the host content contract to the author compiler. The manifest declares `portableContent` with a version and contract digest. This field and `target` are mutually exclusive. After the executor files, `entries` describes the complete migrated source assets in `Content/SourceContent.bin` and the relocatable package graph in `Content/PortableContent.bin`.

The matching game checks the contract, prepares resources for its renderer and builds native packages and a registry. Local derived data is cached separately for resources, packages and containers. Automatic startup waits for preparation before freezing the Mod session. A failed preparation blocks the entire package, including its programs. Authors cannot change modes through a build request.

[UMFMOD v1](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModPackageFormat.h) identifies Mods by persistent GUID, and both read-only inventory inspection and full loading share the same parser. Inspection reads metadata and hashes the file without mounting containers, writing caches, or starting executors. Games can pick installed revisions via `ModManagement` or supply package data directly.

When several compatible archives share a Mod GUID and version, the loader chooses the first one that matches the game's selection. An exact archive pin filters candidates by SHA-256 before that choice.

### ModEnv and executors

At startup, `ModEnv` registers its admission callback and game bridges. Each GameInstance pins its chosen packages before spinning up environments for Mods with executable code. The host validates every implementation's SDK parent, scope, channel, signature, stage, and grants, and executors verify that actual entries line up with those admitted declarations. A missing executor or failed activation aborts the plan, unwinding activated scopes in reverse order while the packages stay pinned.

| Stage | Owner and responsibilities |
| --- | --- |
| Admission | `ModLoader` verifies the archive. `ModEnv` checks the published contracts, groups implementations and files by executor and runs the registered validators before mounting. |
| Sessions and dispatch | `ModEnv` manages GameInstance sessions, World instances, and service registrations, ordering callbacks and handling subscriptions, nested calls, and teardown. |
| WASM execution | `ModWASM` runs the Wasmtime engine, Pulley config, linear memory, imports, and wire protocol—translating return action bytes into continue/replace/cancel and passing projected values separately. |
| Lua execution | The optional `ModLua` module validates UTF-8 files and entry points before mounting. It creates an interpreter per Mod and GameInstance when the session starts. |
| Blueprint execution | `ModBP` resolves SDK parents, instantiates receivers, and invokes callbacks through UE, exposing the active receiver and continuation to the host via the executor interface. |
| Game access | `ModEnv` validates the active instance and scope, while `ModAPI` checks export signatures, object bindings, permissions, and mutability. Service calls enter and exit host dispatch scope via `IServiceScope`. |

Each executor registers a factory with `ModEnv`. The [executor registry](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModEnv/Private/ModExecutorRegistry.cpp) groups classes and files by `executorId` and checks that every required executor is present. `ModAPI` handles call authorization independently of the executor.

Implementations are keyed by `(ModId, ClassId)`: each session spawns one instance per lifecycle class, and each World spawns one per behavior class. All executors share the same game channels—if two WASM classes and two Blueprints subscribe to the same Event, a single fire delivers to all four, while unsubscribed classes receive nothing. Explicit ordering, priorities, and stable keys work uniformly across languages. Each `On` wrapper frame gets one single-use continuation, and a downstream operation that already ran is never replayed if a wrapper later fails.

The game exposes functions and callbacks only, passing signature-defined values and opaque handles. On every call, the host checks the active source, caller, object type, World, player, and read-only rules—a package cannot escalate its grants. Borrowed references expire with the frame, World references expire on map travel, and nested calls restore the outer frame when they return.

Windows, macOS, Linux, iOS, and Android hosts all share one WASM execution model: authors ship standard wasm32 code, and the game links Wasmtime statically for its target architecture. `ModWASM` locks the compiler target to `pulley64`, compiling modules with Cranelift to Pulley bytecode and interpreting them in Pulley. Preparation fails if Pulley isn't available—UMF never falls back to native JIT, package-supplied precompiled code, or third-party dynamic libraries. Fuel, stack, memory, and call limits stay enforced throughout execution.

[ModWasmProtocol.h](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModWASM/Public/ModWasmProtocol.h) specifies the v1 wire protocol. Guests import `umf.v1.invoke` and `umf.v1.next`; frames use little-endian offsets and lengths, opaque 64-bit instance IDs, and a 1 MiB cap per transfer (framing included). The host checks module shape and the declared operation table, and caps unshared wasm32 linear memory at 1024 pages (64 MiB). Keep these limits in mind when reviewing ABI changes.

Legacy native Mod packages have to be rebuilt, with previously nested extension classes moved directly under their SDK parents. Remember that Blueprint code still runs natively in UE—restricting generated calls does not isolate arbitrary engine entry points, cooked asset loading, or resource usage, so rely on the game's admission policy for those risks.

Mod-local class descriptors map member pointers straight to the original C++ fields and methods, keeping a single store per reflected field. The archive codec walks declared Mod fields, skips transient ones, and serializes scalars and UTF-8 strings under stable field names. Strong and weak Mod references stay local, with cycle collection traversing reflected strong links. Game object lookups resolve SDK descriptors and policy-approved handles, and a separate host lease can pin an approved game object alive until released or until World shutdown.

A World becomes ready once registration, service binding, and gameplay-plan publication succeed. On shutdown, stop admitting calls, drain in-flight work, and revoke subscriptions and handles before tearing down World instances; end the GameInstance session only after every World has drained, then release package leases.

## Admit multiplayer peers and restore saves

Multiplayer runs the handshake on the Game Thread. At login, the server compares the base game version, `baseRegistrySha256` from release metadata, generated contracts and Mod GUIDs in load order. Each Mod contributes only its GUID to the identity comparison. The client then verifies the map and full World gameplay plan on the pending connection and acknowledges readiness before the server permits Join. The game handles authentication, replication, map travel, reconnection and additional admission rules.

Save admission matches installed Mods by GUID. A change in Mod version alone does not reject a save. The game's save policy checks the base release and export contract, validates or rewrites references and supplies migrations for each data block version. Check for missing required Mods and incompatible data before World effects run. Preserve optional Mod blocks when appropriate and migrate a copy before writing to a new slot.

## Future design and release gates

Cross-process preview would require a versioned transport and cooked-asset handoff. General preview, broader type projections, worker-thread gameplay calls, dynamic UE reflection or Global Shader registration, and native hot replacement carry no compatibility guarantee today. Any future Global service would remain scoped to GameInstance, and carrying server-player bindings across travel would require reconstructing them in the destination World from stable identity and serializable state.

Before claiming support for any engine build, game version, architecture, build configuration, content backend, or renderer, qualify it in an actual packaged game—verifying mounting, asset discovery and loading, material rendering, and clean teardown, plus WASM/Blueprint callbacks, multiplayer, and saves wherever used.
