<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Security.zh-CN.md)

# Trust, permissions and isolation

[Documentation](README.md) · [Loader settings](Reference/Configuration.md#modloader) · [Framework design](Design.md) · [Troubleshooting](Troubleshooting.md)

Treat the author SDK, the downloaded archive and the capabilities available to a running Mod as separate trust decisions. The author plugin runs in your Editor and includes host tools. Install it from the game's trusted distribution channel. The limits on a packaged WASM program do not protect an Editor running a plugin.

## Before the game accepts a package

1. **Establish origin.** The game decides which platform, session, import or local channel to trust. Verify the publisher through that channel. A GUID and version identify a revision. Neither authenticates a publisher.
2. **Check integrity.** `InspectArchive` can check file structure, payload digests and release compatibility without mounting. Compare the whole-file SHA-256 with an independently approved value. A matching digest from the same untrusted download only establishes consistency.
3. **Apply policy.** Supply the approved bytes and grants to the loader, then check the load result and World readiness. Review every new revision and every target separately.

## Archive approval

`TrustedPackageSha256` is a list of entire archive digests. `PinnedArchives` can bind one Mod ID to an exact digest. The general check runs first. The cooked check applies even to a package declaring only data. [Admission implementation](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Private/ModPackageArchive.cpp)

| `bEnforcePackageAllowlist` | Pure WASM | Cooked assets, Blueprint or mixed |
| --- | --- | --- |
| Unset, empty list | No digest approval required | Exact archive pin required |
| Unset, populated list | Must be listed | Must be listed |
| `True` | Must be listed | Must be listed, even when pinned |
| `False` | No general digest requirement | Listed digest or exact archive pin |

All other selection and compatibility checks still apply. Version pins cannot approve cooked bytes. `Untrusted` can also indicate a missing required permission. Read `FLoadResult::Detail` before changing any settings.

## Who grants access?

- `APIPermissions` supplies names for export declarations. `requiredGrants` in a Mod manifest lists prerequisites. Neither grants anything. Keep sensitive decisions and validation in the game. A read-only view limits mutations through that binding.
- At load time an empty `FLoadPolicy::Grants` map uses the published capabilities. With a populated map an absent Mod ID receives no grants. An explicit empty set limits a Mod to operations with no grant requirement. A missing required grant or service-offer permission can reject the archive.
- `StartExtensionSession` can override the admitted restrictions per Mod. Unspecified IDs inherit their load policy. An explicit first `Prepare` can supply `FWorldPolicy::Grants` when it opens the session. Later Worlds reuse the session. Keep overrides consistent with admission. [Session selection](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModEnv/Private/ModGameInstanceSession.cpp)
- For example, to deny permission-bearing operations for one particular Mod, put its canonical ID in the grant map with an empty set. To permit `ScoreWrite`, include that name for the selected ID and ensure the API declaration requires it. Validate the requested score change in gameplay code too.

## Execution boundaries

**WASM** runs in Wasmtime with Pulley, unshared linear memory, bounded transfers, fuel and call limits. The host accepts the `umf.v1` imports `invoke` and `next` and checks caller, frame and operation. It supplies no general WASI file, process or network interfaces. Review host operations for indirect access, excessive work and side effects. A trap cannot roll back committed gameplay.

**Blueprints and assets** run or load through UE. An engine library reachable from a graph, object creation during loading, malformed content or expensive asset work lies outside the WASM sandbox. Restrict allowed sources and asset types, review exact archives and qualify the cooked backend. A mixed archive has both risk profiles.

For network play, compare approved gameplay identities and require the ready-plan acknowledgment. Keep authentication, authority, replication and save validation under game control. Exclude credentials, private download URLs and personal information from shared logs.
