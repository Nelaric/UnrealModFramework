<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Design.zh-CN.md)

# Framework design

UnrealModFramework gives Unreal Engine games explicit mod capabilities. The framework supplies export, authoring, package admission and extension mechanisms. The game defines what a mod may change and decides when that change affects gameplay. Use shared conventions first and add game-specific configuration where a convention cannot express the policy. Arbitrary interception of game functions and gameplay replacement by file-path priority are outside the framework's scope.

## Components and public boundaries

| Component | Responsibility |
| --- | --- |
| ModRuntime | `ModLoader` admits packages, mounts content and owns process-level package lifetimes. `ModAPI` manages scoped API bindings and World extensions. `ExportMetadata` defines export declarations and options. `HAL` supplies platform directory notifications. |
| Host Editor and tools | `BlueprintIntegration` provides the Blueprint export workflow, `ExportCodeGenerator` supplies saved exports for builds, and `ModRuntimeEditor` builds the host SDK. MHT validates and produces the exported contract. MST supports the host source build. MBT builds and verifies UE targets. MDT produces the game SDK and authoring editor. |
| Game SDK | Carries public declarations, supported projections, ABI and reflection identities. The host and author variants share those identities and build for their own targets. |
| ModDevelopmentSDKEditor | Runs in an independent author project with the game's SDK and matching UE Editor. Authors use it to submit assets, declarations and approved native source. |
| Local Mod packaging | Uses the installed game SDK to cook content, compile any native extensions and write one archive for the Editor platform's target set. Mod assets and sources stay on the author's machine. |

The game depends on ModRuntime. Game-specific behavior and private types stay in the game and exports compile with their owning modules. Runtime modules depend on Runtime-compatible components. The authoring environment uses the public SDK and versioned protocols and runs independently of the game's source.

Define projections, supported signatures, ownership and host connections at build time. Reject ambiguous or unsupported exports in the build. Runtime checks apply the published contract to live objects, scopes and grants. Preserve the declared UE reflection and Blueprint override semantics. Keep published module names, `/Script` identities, Mod IDs and package roots stable or migrate them explicitly. Distribute the matching SDK as a unit. Keep packaging and content backend changes compatible with the public declarations and callbacks.

The Editor builds the game SDK at `Saved/ModTools/DevelopmentSDK/<platform>/<plugin-name>` from a snapshot of the validated public artifacts. The required compiler, contract and ABI checks and the final cancellation check precede the atomic write of the SDK's `Manifest.json`. A failed rebuild restores the preceding SDK files in the same plugin directory. If the process was interrupted, the next build completes recovery.

The generated game SDK defines the IDs, types, signatures and capabilities of a specific game release. The framework's API reference describes the public integration entry points. [API reference](API/README.md)

## Prepare a World and manage its lifetime

| Lifetime | Owns |
| --- | --- |
| Process | Admitted archives, mount identities and loaded native images. Only one revision may claim a mounted Mod ID or cooked package root. PIE sessions in the same process share mounts. |
| GameInstance session | The package set and any per-Mod grant restrictions fixed by the first World preparation. Later Worlds reuse them. The game ends the session after its Worlds drain. |
| World | The plan, callbacks, content decisions, services and Patch effects. Each World has its own readiness, permissions and handles. |
| Local player or object | Player bindings follow the local player and World. Object bindings are valid for their owning scope and live target. Additional player policy belongs to the game. |

Declare content slots and Patch anchors and set any admission, permission, save or gameplay checks before preparing the World. Once admitted, Mods can use the host's published capabilities by default. The game can supply exact per-Mod grants in its load or World policy to limit that access. Dependencies precede consumers, with Mod ID breaking ties. Missing required dependencies, conflicting selections and cycles fail preparation. Preparation registers extensions and service offers, applies eligible Patches and runs binding callbacks before the game can open gameplay on the ready plan. Mount notifications report package results separately. A standalone gameplay World can prepare on its first gameplay tick. A game with its own admission gate prepares explicitly and handles failure at that gate.

Perform gameplay API calls, extension operations and callbacks on the Game Thread. The game owns provider objects and retains their registrations for as long as they are needed. Revocation, invalid objects or scope teardown invalidate access. Reacquire bindings after a change of World or player context.

On World shutdown, stop admitting calls, drain active dispatch and release framework-owned effects and bindings. The game compensates for gameplay side effects. A departing Mod receives its before-unload notification while its content remains mounted and must release held references. Active leases and UE references can delay unmounting. Start a new session to change the selected set. Use a new process to replace a native revision or resolve incompatible process-level identities.

## Call exported APIs

An API exposes an explicit provider. The supported generated profile is synchronous, Game Thread and `ReturnError`. World APIs use registered live objects. The supported Player example uses local player subsystems. Blueprint instance exports support scalar inputs and scalar or void results. C++ exports can also use the public object inputs and results defined by the SDK.

Match the scope, signature, type and any applicable grant restrictions. A binding exposes its published view. A host export can explicitly publish the wider `FullView` surface. Treat values and object references according to their generated projection. Check the result status before consuming outputs. Wrong thread, denied grants, unavailable objects, expired bindings and mismatched signatures are ordinary errors. An explicitly declared native business failure uses its published code and failure representation. Side effects may already have taken place when a call fails.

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

MDT projects the published game types into UE classes such as `UExampleCharacterModBehavior` in `GameExport`. The behaviors descend from `UModBehavior`, an independent `UObject` root, and preserve the published behavior inheritance. The packager discovers concrete lifecycle and behavior Blueprints. World preparation creates one instance per concrete leaf within each Mod and registers it against the package's declared channels, signatures and grants. Each generated callback has a reflected `ExecuteX()` entry. Blueprint overrides use that entry, and the default `ExecuteX_Implementation()` forwards to the C++ virtual `X()`.

Behavior Blueprints own their fields and receive synchronous, parameterless override events. Each public behavior header defines the class and its member APIs, Hook overrides, and Event bindings. Member calls borrow the active callback's source or use a binding issued by the World for an authorized object, provider, service, or API result. The host keeps the calling tokens private to the projection and validates each call through the existing native table. Delegates bound to an object observe events from that source. A behavior parent projected from a game Blueprint restricts inherited overrides to source objects of that Blueprint class. **Next Mod Hook** continues an authorized On wrapper with the existing input. The World dispatcher's continuation, ordering and teardown rules apply. The existing manual binding path also supports the declared payload and operation combinations.

## Resolve content, services and World Patches

- **Content.** The game defines slots, logical IDs, accepted asset types and allowed actions. A Mod may provide, replace or disable an entry. A valid explicit winner takes precedence. Otherwise the highest priority wins and the base game is the fallback. Tied top Mod candidates fail resolution. A winning disable suppresses the entry. Resolve at the gameplay decision point and observe UE asset ownership when loading it.
- **Services.** World services match the declared provider, type, signature, version range and grant. Provide them during **On Mod Register** or from the configured Patch Actor. Consumers acquire typed bindings during **On Mod Bind**. Missing, ambiguous or incompatible required services fail preparation. Owner, target or World invalidation expires the binding.
- **World Patches.** A Patch requires a game-defined anchor and grants. It spawns an Actor, attaches a scene component at an approved point or registers a cooked data asset. Plans validate conflicts, dependencies and service requirements. Actor and component effects run on authority. A required unavailable effect fails preparation. A declared wait can defer an eligible optional Patch until the anchor appears. World shutdown removes framework-owned effects.

Block gameplay when the plan fails. Recover from rejected packages, dependencies, missing grants or invalid plans by correcting the input or policy and preparing a new session or World as appropriate. Game side effects require game-specific compensation.

## Package trust and native ABI

The loader selects the host payload and checks release compatibility and the configured archive policy. Native libraries run with the game's privileges. Extension bindings use the published contract and gameplay grants.

Independent native callbacks use the generated headers and versioned C ABI. Match the host table version and size, the registration signature, native ABI and target. Use fixed-width values, explicit lengths and opaque handles. Keep C++ object layouts and exceptions within their owning side. Callback buffers, projected objects and continuation handles are borrowed for that invocation. Follow the generated ownership contract for separately owned handles. The game owns UE objects.

Native registration runs on the Game Thread per World. Shutdown drains callbacks before calling the registered close function. An extension must stop its own work before close returns. The host manages library lifetime.

### Native SDK authoring

MHT produces the public export contract and host bindings. MST prepares the host Hook sources. MDT reads the generated contract and publishes standalone C++20 behavior classes, registration adapters and the matching client for the existing host API tables. A local packaging step reads the author's marked declarations in the selected project's or content plugin's `Source/<Module>/` tree, creates `.generated.h` headers and compiles the registration translation unit with the SDK-managed compiler.

The native SDK allocates one automatic behavior or lifecycle instance for each concrete leaf class in the current Mod and World. Base classes still have type descriptors and can be explicitly constructed where allowed. An instance has its own identity and state. Every callback frame has a receiver, a context, a borrowed game source view and a continuation if applicable. Nested frames restore the outer frame when they return. The host validates native declarations against published channels, signatures, stages and operation grants when callbacks register. The package carries any declared dependencies, services and content patches. The World dispatcher applies the existing ordering and continuation rules.

Mod-local class descriptors bind member pointers to the original C++ fields and methods. Reflected fields have one store. The archive codec traverses declared Mod fields, skips transient values, and writes scalar and UTF-8 string values under stable field names. Strong and weak Mod references have local lifetimes, and cycle collection visits reflected strong links. Game object queries resolve SDK descriptors and policy-approved handles. A separate host lease can keep an approved game object alive until release or World shutdown.

Native SDK libraries export `UMF_RegisterExtensionsV2`. A V2 session delivers load completion after registration and World Ready after the plan is validated and made ready. The host owns the dispatch drain, invokes close and releases session handles and references before closing the image. Libraries using `UMF_RegisterExtensionsV1` use their V1 table and callback layouts. Native SDK objects and descriptors live in the Mod library. The C ABI exchanges only versioned records, opaque identities and bounded buffers.

## Admit multiplayer peers and restore saves

The game integrates the Game Thread handshake into its connection flow. At login the server checks admitted Mod releases, generated contracts and base release. Before entering gameplay, the client verifies the map and server gameplay plan on the pending connection, then acknowledges its local ready plan. The server gates join on that acknowledgment. Compare exact archive identities by default. Compatible targets with different registries use a publisher-approved common base compatibility digest. An explicit gameplay release mapping can identify equivalent artifacts. The game owns identity, replication, travel, reconnection and additional admission policy.

Store release and schema identities, Mod-owned data blocks and stable logical or persistent references. The game's save policy approves old releases, validates or rewrites references and supplies sequential migrations. Admit the save before applying World effects. Missing required Mods or incompatible data block loading. Carry forward missing optional Mod blocks when applicable. Migrate a copy, validate it and publish to a new slot.

## Future design and release gates

Local preview covers behavior supplied by the game's authoring host. A future cross-process preview needs a versioned transport and cooked asset handoff. General-purpose preview, wider type projections, worker-thread gameplay calls, dynamic UE reflection or Global Shader registration and native hot replacement carry no current compatibility commitment. A future Global service scope remains GameInstance-local. A future server-player binding crossing a map change should be rebuilt in the destination World from stable player identity and serializable state.

Qualify each claimed engine build, game version, architecture, build configuration, content backend and renderer with an actual packaged game. Verify mount, asset discovery and loading, material rendering and teardown. Qualify native callbacks, multiplayer and save behavior separately.
