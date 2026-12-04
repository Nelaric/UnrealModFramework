<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Contracts.zh-CN.md)

# Runtime contracts

The generated game SDK defines the published IDs, signatures, projections and capabilities for a release. Use the generated declarations and API reference for individual entry points. [API reference](API/README.md)

## Scope, readiness and shutdown

| Lifetime | What it owns |
| --- | --- |
| Process | Admitted packages, mount identities and loaded native images. One mounted revision may claim a Mod ID or cooked package root at a time. PIE sessions in the same process share mounts. |
| GameInstance session | The first World preparation fixes the selected package set and its admission grants. Later Worlds reuse that selection. The game ends the session after its Worlds drain. |
| World | The extension plan, mod callbacks, content decisions, services and Patch effects. Each World has its own readiness, permissions and handles. |
| Local player and object | Supported player bindings follow the local player and its World. An object binding is valid for its owning scope and live target. The game owns any additional player policy. |

Prepare before gameplay. The game declares content slots and anchors and supplies the admission, grants and optional save and gameplay checks. Preparation orders dependencies before their consumers and breaks ties by Mod ID. Missing required dependencies, conflicting selections and dependency cycles fail preparation. It registers extensions and service offers, applies eligible Patches and runs binding callbacks before exposing a ready plan. Package load notifications report mount results separately from World readiness. Standalone gameplay Worlds can prepare on their first gameplay tick if the game did not prepare them. Games with their own admission gate should prepare explicitly and handle failure before allowing gameplay.

Call gameplay APIs and extension operations on the Game Thread. Open providers for live instances and retain their registration for the required lifetime. Bindings grant scoped access. The game retains ownership of the underlying object. Revocation, world teardown, invalid objects or expired scopes invalidate access. Reacquire bindings after changing World or player context.

When a World stops, it stops admitting new calls, drains active dispatch and releases its owned effects and bindings. The game handles compensation for gameplay side effects. A departing Mod gets its before-unload notification while content is still mounted. Release references in that callback. Active leases or UE references can delay unmount, and replacing a native revision requires a new process.

## API calls

- The supported generated profile is synchronous and uses Game Thread and `ReturnError`. World APIs address explicitly provided objects. The supported Player example uses local player subsystems. Blueprint instance exports support scalar inputs and a scalar or void result. C++ exports also support the public object inputs and results described by the SDK.
- The caller must have the required grants and match the type, signature and scope. A successful binding exposes only the published view. An explicitly requested `FullView` exposes a wider supported surface and requires its own grant. Treat values and object references according to the generated projection.
- Handle result status before using outputs. Wrong thread, denied grants, incompatible signatures, expired bindings and unavailable objects are ordinary errors. Published native business failures use stable codes and the declared failure representation. Code outside the API's own contract can already have produced side effects.
- Preserve compatible names where the generator supports aliases. A former name must retain its signature and applicable policy. Preserve the meaning of published IDs. A breaking change to the signature, projection, ownership, permissions, threading or execution semantics needs a new major contract version, a new ID or an explicit compatible adapter. Rebuild the matching SDK and host, and assess Cook, networking and save compatibility independently.

## Hooks and Events

A Hook extends one operation. When no override participates, the host runs its original operation. A declared Event publishes a fact explicitly. Both have World scope. An authority-only Hook runs the original operation on a client without dispatching Mod callbacks. An authority-only Event rejects client publication. An authorized Mod publisher also needs the definition's publish grant.

| Hook stage | Contract |
| --- | --- |
| `Pre` | Observe inputs or, with separate grants and enabled operations, modify them or cancel with a valid result. Cancellation skips `On` and `Post`. |
| `On` | Run the host operation or the selected authorized replacement. Where wrapping is allowed, each wrapper must call its continuation exactly once within the callback. |
| `Post` | Observe the successful outcome. Result modification requires an explicit operation and grant. A failure here can follow a committed core operation. Check both the status and commit state. |

C++ auto Hooks open `Pre`, `On` and `Post` by default, with input modification, cancellation and replacement available under grants. The host may disable individual stages. Blueprint Hooks default to observation in `Post`. Unsupported operation or payload combinations fail validation. A Hook rejects re-entry for the same source and channel. Hook subscriptions use a stable snapshot during dispatch. Within each stage, declared before/after constraints take precedence, then lower numeric priorities run first and stable Mod and handler IDs break ties. Cycles and competing replacements fail validation.

`Immediate` Events dispatch synchronously. `NextTick` Events enqueue a payload for delivery on a World tick and return an error when the queue is full. Use the ready World and a live source. A queued delivery can be discarded if its source or payload expires or the World closes. Subscriptions use deterministic ordering. Removal normally takes effect after the current dispatch. A definition with immediate unsubscription can suppress the rest of that listener's current dispatch. A listener error is reported and other valid listeners continue. A recursive publish in the same channel is rejected.

Extension payloads are limited to supported scalars, reflected value projections and World object projections. Values expose the declared fields, and object views are read-only and valid within the callback. Follow the SDK's payload and operation restrictions.

## Content, services and World Patches

- **Content** uses game-defined slots and logical IDs with allowed asset types and actions. A Mod may provide, replace or disable a registered logical entry subject to the slot policy. A valid explicit winner takes precedence. Otherwise the highest priority wins, the base game is the fallback, and a tie between top Mod candidates is an error. A winning disable suppresses the entry. Resolve content at the gameplay decision point and follow UE ownership rules for assets you load.
- **Services** are World-scoped and match the declared provider, type, signature, version range and grant. Provide a declared service during **On Mod Register**, or from the configured Patch Actor. Consumers acquire a typed binding during **On Mod Bind**. Required absent, ambiguous or incompatible services fail preparation. A service binding expires if its owner, target or World becomes invalid.
- **World Patches** need a game-defined anchor and grants. Supported effects spawn an Actor, attach a scene component at an approved point, or register a cooked data asset. Plans check conflicts, dependencies and service requirements. Actor and component effects are authority-side. A required unavailable effect fails preparation. A declared optional wait may defer an eligible Patch until its anchor appears. Effects owned by the framework are cleaned up when the World closes.

A failed preparation blocks gameplay in that World. Treat mount failure, rejected dependencies, denied operations and invalid plans as recoverable errors where the caller can correct the input or policy. Start a new session for a changed selection. Restart the process when process-level native or package identities prevent recovery.

## Trust and native ABI

Package authenticity, package admission, SDK compatibility, native permission and gameplay grants are separate checks. A publisher's signature authenticates the archive's origin. A trusted native library runs with the game's process privileges. Enable native execution only for approved packages. Permission checks apply to framework entry points and calls. [Package admission](ModPackaging.md#install-and-load)

Use the generated SDK headers and the versioned C ABI for independent native callbacks. Match the host's table version and size, each registered signature, the native ABI and the platform target. The C boundary uses fixed-width values, explicit lengths and opaque handles. Keep UE layouts, C++ objects and exceptions on their owning side. Input, output, projected object and continuation handles are borrowed for the current callback. Follow the header for any separate owned handles. The game owns UE objects.

Native registration runs on the Game Thread for each World. Shutdown drains callbacks before invoking the registered close function. Stop work started by the extension before returning from close. The host controls the shared library's lifetime.

## Multiplayer and saves

Games integrate the Game Thread handshake into their connection flow. The server checks the client's base release, generated contracts and admitted Mod releases during login. The client verifies the server's map and gameplay plan on the pending connection before entering gameplay and acknowledges its ready plan. The server gates join on that acknowledgment. Use a publisher-approved common base compatibility digest when compatible targets have different registries. By default, peers compare exact Mod archive identities. Explicit gameplay release mappings can declare equivalent artifacts. Games own identity, replication, travel, reconnect and any additional admission policy. [Handshake API](../ModRuntime/Source/Runtime/ModAPI/Public/ModExtensionSession.h)

Store published release and schema identities, Mod-owned data blocks and stable logical or persistent references. The game's save policy approves old releases, validates or rewrites references and supplies sequential migrations. Admit the save before applying World effects. Missing required Mods or incompatible data block loading. Missing optional Mod blocks can be carried forward. Migrate a copy and publish the result to a new slot after validation. [Save API](../ModRuntime/Source/Runtime/ModAPI/Public/ModExtensionSave.h)
