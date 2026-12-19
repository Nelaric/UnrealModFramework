<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Security.zh-CN.md)

# Trust, permissions and isolation

[Documentation](README.md) · [Loader settings](Reference/Configuration.md#modloader) · [Framework design](Design.md) · [Troubleshooting](Troubleshooting.md)

Treat the author SDK, downloaded `.mod` archives, and runtime Mod permissions as three separate trust decisions. The author SDK plugin runs natively inside your Unreal Editor and bundles host tools, so only install it from the game's trusted channel—the sandbox around packaged WASM code does nothing to protect an Editor running an untrusted plugin.

## Community Mods load by default

The [loader](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Private/ModPackageArchive.cpp) accepts selected WASM, Lua, Blueprint, asset-only and mixed packages without per-archive approval. This applies to local files, imports and platform downloads, including updates. Players should install Mods and dependencies from sources they trust.

UMF checks the archive layout, payload hashes, game compatibility, dependencies and required grants. Cooked content must also match the target and pass UE container checks, including Pak signatures when the game requires them. A GUID and version identify a release. An archive SHA-256 identifies the exact bytes. Neither identifies the publisher or guarantees safe behavior.

## When a game requires approval

Enforce the game's rules **before loading**. Filtering a completion event is too late because UE may already have loaded content.

1. Use `StartupPackageSource()` to supply selected paths at startup, or disable automatic discovery and control loading explicitly. Apply the same rules to imports, dependencies, updates, profile changes and manual loads. A startup source controls only startup.
2. Use `InspectArchive` to read a file and compute its digest without mounting it. If you require exact bytes, compare `Package.ArchiveSha256` against a digest obtained independently through your game's trusted channel.
3. Pass the selected inputs to `LoadPackage` or `LoadPackageSet`. Set `Selection.Enabled` to the selected IDs and pin exact bytes in `Selection.Archives` when needed. An unset enabled set admits all eligible IDs, and a pin only constrains its own ID. Check the load results and World readiness.

For example, if only Mod A may run, explicitly enable only A. Pinning A's digest by itself still leaves Mod B eligible. If A requires B, apply the same checks to B before adding it to the selection. To select nothing, supply an explicitly empty `Selection.Enabled` set.

See [Migration](Migration.md) if your game used the former archive settings.

## Who grants access?

- `APIPermissions` simply registers permission names for export declarations, and `requiredGrants` in a Mod manifest lists what the Mod expects—neither one actually grants anything. Keep sensitive decisions and validation in game code; a read-only view only prevents mutations through that binding.
- At load time, an empty `FLoadPolicy::Grants` map permits all published capabilities. As soon as the map has entries, any Mod ID left out gets no grants at all, and mapping an ID to an empty set restricts that Mod to operations requiring no grants. Missing a required grant or service-offer permission can reject the archive outright.
- `StartExtensionSession` can override admitted restrictions per Mod, with unlisted IDs inheriting their load policy. An explicit first `Prepare` can supply `FWorldPolicy::Grants` when opening the session, which subsequent Worlds then reuse. Keep session overrides consistent with admission rules. See [ModGameInstanceSession.cpp](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModEnv/Private/ModGameInstanceSession.cpp).
- For example, to block all permission-gated operations for one Mod, map its canonical ID to an empty set. To allow `ScoreWrite`, include `ScoreWrite` under that ID and mark the API declaration as requiring it—and still validate the requested score change in gameplay code.

## Execution boundaries

**WASM** executes inside Wasmtime with Pulley, unshared linear memory, transfer size caps, and fuel/call limits. The host only exposes `umf.v1.invoke` and `umf.v1.next`, validating the caller, frame, and operation on every call, with no general WASI filesystem, process, or network APIs. Even so, audit your exported host operations for indirect access, heavy CPU work, and side effects—a WASM trap cannot roll back gameplay state that already committed.

**[Lua](../UnrealPlugins/ModExtensions_Lua/README.md)** runs in a separate interpreter environment per Mod and GameInstance. Scripts can import bundled modules. System I/O, native modules and dynamic code loading are unavailable. Nested callbacks share the outer call's budget. Time checks cannot interrupt a native game method already in progress. The archive ships source text, so keep secrets out of scripts.

**Blueprints and assets** run or load directly inside Unreal Engine. Engine calls from a Blueprint graph, object construction during loading, malformed files and expensive asset processing all fall outside the WASM sandbox. This also applies to packages described as data-only and to the cooked part of a mixed package.

In multiplayer, verify approved gameplay identities and require the client's ready-plan acknowledgment—keeping auth, authority, replication, and save validation firmly in game code. Strip credentials, private download URLs, and personal data from any shared logs.
