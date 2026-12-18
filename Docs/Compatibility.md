<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Compatibility.zh-CN.md)

# Compatibility and limitations

[Documentation](README.md) · [Migration](Migration.md) · [Game release](Reference/Tools.md) · [Troubleshooting](Troubleshooting.md)

The [plugin descriptor](../UnrealPlugins/ModFramework/ModFramework.uplugin) identifies this checkout as **1.0.0-beta.1**. For an installed version, find its release and select the corresponding [Git tag](https://github.com/Nelaric/UnrealModFramework/tags) in GitHub's branch selector. Read that revision's README, docs and SDK. The public API site and `main` may describe newer behavior. A descriptor version alone does not establish public release availability.

## How to read the matrix

**Official support** comes from the release or game publisher's explicit commitments. **Targeted** means the implementation names a build path. **Verified** requires a recorded result for that exact combination. **Experimental** applies when identified by the publisher. **Unverified** covers combinations without such evidence. **Unsupported** below means a known implementation restriction. CI entries describe configured jobs only.

## Engine and build hosts

| Environment | Status and requirements |
| --- | --- |
| UE 5.6.1 | Development and [CI baseline](../Scripts/CI/common.py). Match the author plugin's Editor platform, architecture and BuildId. |
| Later UE versions | Project target. Rebuild and qualify each upgrade. Earlier engines have no stated support here. |
| Windows x64, Linux x64, macOS ARM64 | [Host packaging definitions](../Scripts/CD/dependencies.py) and Editor job configurations exist. Choose the matching host archive when published. |
| macOS x64 | Source toolchain and game target exist. No dedicated prebuilt host in the current release packaging matrix. |
| Android and iOS/iPadOS | Game targets. Author on a matching desktop Editor. Cook iOS on a Mac. |

## Game targets

The [target table](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModPackageTargets.inl) and [mobile entries](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModContentTargets.inl) define these exact `cookTarget` values. The last column refers to the [workflow definitions](../.github/workflows/check.yml). No row implies a passed build or verified device.

| Game | `cookTarget` | UE cook platform | Configured CI scope |
| --- | --- | --- | --- |
| Windows x64 | `Win64/x64` | `Windows` | Editor, Game |
| Linux x64 | `Linux/x64` | `Linux` | Editor, Game |
| macOS Intel | `Mac/x64` | `Mac` | No dedicated job |
| macOS Apple Silicon | `Mac/arm64` | `Mac` | Editor, Game |
| Android ARM64 | `Android/arm64` | `Android_ASTC` | Game |
| iOS / iPadOS ARM64 | `IOS/arm64` | `IOS` | Unsigned iOS build and cook |

Architectures outside this list, including Windows/Linux ARM64 game targets and iOS simulators, have no supported game package route here. Compiler archive names and test fixture names do not extend the runtime matrix.

## Execution and content

| Combination | Contract or limitation |
| --- | --- |
| Editor / PIE | Windows with **Allow Cooked Content in the Editor** is required to mount cooked Mods in an uncooked Editor. Match the active container backend. This restriction concerns cooked content. |
| Development / Shipping | The release publisher accepts a verified Game link receipt for these configurations. Qualify each staged game separately, including renderer, shutdown, platform policy and available logging. |
| Pure WASM | One wasm32 payload. No `target` or cook. Requires a compatible game, API and WASM backend. No guest native library fallback. |
| Assets / Blueprint | One cook target per archive. Requires approved bytes and matching UE content. Blueprint behavior additionally requires matching host classes. |
| Mixed | Both sets of requirements apply. A foreign cook target rejects the whole package before WASM execution. |
| Pak / IoStore | Both paths require Pak support. IoStore also requires the active IoStore backend. A loose-file Editor backend alone is insufficient. Use unencrypted Mod containers. |

## Version relationships

1. **Framework** — Keep host tools, runtime, generator templates and SDK from compatible revisions. Current formats include UMFMOD v7, WASM protocol v1, extension declarations v3 and packaging requests v0. These numbers evolve independently.
2. **Game** — The installed project, host metadata and package must agree on `gameProjectId`. Use a persistent `ProjectID`. Without a valid ID the fallback is the lowercased project name. A missing or invalid project version can fall back to the SDK version. Published release metadata uses the release registry's version directory.
3. **SDK** — By default `baseReleaseVersion` and `sdkVersion` match exactly. Publisher ranges can replace those comparisons, never the game ID or operation signatures. Cooked packages additionally match platform, architecture, cook platform, UE version through patch and backend. [Loader comparison](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Private/ModArchiveRelease.cpp)
4. **Mod** — Preserve the GUID and publish a new version for a changed revision. Dependencies use an inclusive minimum and exclusive upper bound. Equivalent platform builds may share a Mod version and still have different SHA-256 digests. Multiplayer equivalence and save migration need explicit game policy.
