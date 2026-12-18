<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Security.zh-CN.md)

# Trust, permissions and isolation

[Documentation](README.md) · [Loader settings](Reference/Configuration.md#modloader) · [Framework design](Design.md) · [Troubleshooting](Troubleshooting.md)

Treat the author SDK, downloaded `.mod` archives, and runtime Mod permissions as three separate trust decisions. The author SDK plugin runs natively inside your Unreal Editor and bundles host tools, so only install it from the game's trusted channel—the sandbox around packaged WASM code does nothing to protect an Editor running an untrusted plugin.

## Before the game accepts a package

1. **Verify where it came from.** Your game controls which download platforms, sessions, imports, or local folders it trusts—authenticate publishers through those channels. A GUID and version only identify a revision; they don't prove who published it.
2. **Check integrity.** `InspectArchive` validates archive structure, payload hashes, and release compatibility without mounting anything. Compare the whole-file SHA-256 against an independently approved digest (a hash shipped alongside the same untrusted download only proves the bytes weren't corrupted in transit).
3. **Enforce policy.** Pass the approved bytes and grants to `ModLoader`, then check both the load result and World readiness. Review every new revision and every target platform separately.

## Archive approval

`TrustedPackageSha256` lists approved whole-archive digests, while `PinnedArchives` ties a single Mod ID to an exact digest. The general allowlist check runs first, and the cooked-content check applies even when a package only declares data assets. See [ModPackageArchive.cpp](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Private/ModPackageArchive.cpp).

| `bEnforcePackageAllowlist` | Pure WASM | Cooked assets, Blueprint, or mixed |
| --- | --- | --- |
| Unset, empty list | No digest approval required | Exact archive pin required |
| Unset, populated list | Must be listed | Must be listed |
| `True` | Must be listed | Must be listed, even when pinned |
| `False` | No general digest requirement | Listed digest or exact archive pin |

All other selection and compatibility checks still apply, and version pins never approve cooked bytes. Remember that `Untrusted` can also mean a missing required permission—read `FLoadResult::Detail` before tweaking settings.

## Who grants access?

- `APIPermissions` simply registers permission names for export declarations, and `requiredGrants` in a Mod manifest lists what the Mod expects—neither one actually grants anything. Keep sensitive decisions and validation in game code; a read-only view only prevents mutations through that binding.
- At load time, an empty `FLoadPolicy::Grants` map permits all published capabilities. As soon as the map has entries, any Mod ID left out gets no grants at all, and mapping an ID to an empty set restricts that Mod to operations requiring no grants. Missing a required grant or service-offer permission can reject the archive outright.
- `StartExtensionSession` can override admitted restrictions per Mod, with unlisted IDs inheriting their load policy. An explicit first `Prepare` can supply `FWorldPolicy::Grants` when opening the session, which subsequent Worlds then reuse. Keep session overrides consistent with admission rules. See [ModGameInstanceSession.cpp](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModEnv/Private/ModGameInstanceSession.cpp).
- For example, to block all permission-gated operations for one Mod, map its canonical ID to an empty set. To allow `ScoreWrite`, include `ScoreWrite` under that ID and mark the API declaration as requiring it—and still validate the requested score change in gameplay code.

## Execution boundaries

**WASM** executes inside Wasmtime with Pulley, unshared linear memory, transfer size caps, and fuel/call limits. The host only exposes `umf.v1.invoke` and `umf.v1.next`, validating the caller, frame, and operation on every call, with no general WASI filesystem, process, or network APIs. Even so, audit your exported host operations for indirect access, heavy CPU work, and side effects—a WASM trap cannot roll back gameplay state that already committed.

**Blueprints and assets** run or load directly inside Unreal Engine. Any engine library reachable from a Blueprint graph, object construction during asset loading, malformed content, or expensive asset work sits outside the WASM sandbox. Restrict allowed sources and asset classes, review exact archives, and qualify the cooked backend. Mixed packages carry both risk profiles.

In multiplayer, verify approved gameplay identities and require the client's ready-plan acknowledgment—keeping auth, authority, replication, and save validation firmly in game code. Strip credentials, private download URLs, and personal data from any shared logs.
