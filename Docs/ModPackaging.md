<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](ModPackaging.zh-CN.md)

# Mod packaging and distribution

Publish a matching staged game and author kit for each game release. The publisher runs the build service, selects the package kind and signs the result. The author submits content and declarations once through the [authoring editor](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md).

## Release targets and build environment

| UBT platform | Architectures | UE Cook platform |
| --- | --- | --- |
| Win64 | x64, arm64 | Windows |
| Linux | x64 | Linux |
| LinuxArm64 | arm64 | LinuxArm64 |
| Mac | x64, arm64 | Mac |

`all` is the default package kind and requires all six targets. `windows-linux` requires the first four targets, and `macos` requires both Mac targets. Node keys use `<UBT-platform>-<architecture>`. The service must have every target in the selected kind. ARM64EC and a universal Mac image are outside this matrix. Each Mac architecture uses a separate thin image. [Target definitions](../ModRuntime/Source/Runtime/ModLoader/Private/ModPackageTargets.inl)

Use a full matching UE build with the target Engine libraries, UBT, AutomationTool, Turnkey, compiler, system SDK and shader tools. Win64 uses MSVC and the matching Windows SDK and Engine libraries. Linux and LinuxArm64 use the toolchain and sysroot selected by UE. Mac uses an authorized Mac with Xcode, Metal and the macOS SDK. Provision all target libraries before preparing a node. An installed Editor alone may lack the Game architectures or tools. Keep UE and platform SDK installations on authorized build machines and follow the applicable distribution terms. [Unreal Engine EULA](https://www.unrealengine.com/eula/unreal) · [Linux toolchain requirements](https://dev.epicgames.com/documentation/unreal-engine/linux-development-requirements-for-unreal-engine) · [macOS requirements](https://dev.epicgames.com/documentation/unreal-engine/macos-development-requirements-for-unreal-engine)

The worker prepares `Development` or `Shipping` releases using `Pak` or `IoStore`. Native callbacks require Pak for all selected targets. The target matrix describes tooling inputs. Validate the exact release and backend in the game before publishing support. [Release gates](Architecture.md#future-design-and-release-gates)

## Deploy the build service

Use a verified [game SDK bundle](GameIntegration.md#generate-the-game-sdk) and the matching game source, starting with a copy that does not already contain the generated host SDK. Use absolute paths in the node and service configurations. Run the following commands from the repository root, using `python3` where appropriate.

1. **Set the signing identity.** The signing host needs Python 3.11+, OpenSSH and OpenSSL 3. Generate an Ed25519 archive signing key. Keep the private key on the signing host. Copy the printed hexadecimal public key into each node configuration. Manage SSH host keys separately.

   ~~~sh
   openssl genpkey -algorithm ED25519 -out build.pem
   python ModRuntime/Packaging/Service.py public-key build.pem
   ~~~

2. **Prepare each node.** Install Python 3.11+, OpenSSH, the build tools for its assigned targets and the matching framework tools. The worker uses Turnkey with the node's authorized installation sources. The following example prepares two Windows targets. Its `engine` path points at the UE `Engine` directory.

   ~~~json
   {
     "project": "D:/Game/MyGame.uproject",
     "editorTarget": "MyGameEditor",
     "gameTarget": "MyGame",
     "engine": "D:/UE/Engine",
     "mbt": "D:/UMF/ModBuildTool.exe",
     "mdt": "D:/UMF/ModSDKTool.exe",
     "bundle": "D:/SDK/MyGameSDK",
     "configuration": "Shipping",
     "backend": "Pak",
     "release": "1.0",
     "buildPublicKey": "<64 lowercase hexadecimal characters>",
     "targets": ["Win64-x64", "Win64-arm64"]
   }
   ~~~

   ~~~text
   python ModRuntime/Packaging/Worker.py prepare node.json D:/Releases/1.0
   ~~~

   The worker installs the host SDK, builds the target game and cooks and stages the base release. It publishes a Stage and the matching data for future Mod builds after validation. Use the prepared Stage when distributing the game.

3. **Bind the SSH endpoints.** Use dedicated public-key accounts with OpenSSH `ForceCommand`. The signing host is the only client of the workers. Bind each worker account to `Worker.py serve <prepared-node-directory>` and the author-facing account to `Service.py serve <service-release-directory>` with absolute paths and a fixed Python interpreter. Disable interactive shells, port forwarding, agent forwarding and user-controlled environment variables. Keep protocol stdout available and send diagnostics to stderr. Pin each endpoint's dedicated Ed25519 SSH host key.

   Compilers and the UE Cooker process submitted material. Run jobs in low-privilege, isolated environments without private keys or sensitive data. Constrain network access, storage, concurrency and process lifetime. For untrusted submissions, restore or replace the worker environment after each job. Keep the signing credentials and writable signing installation unavailable to workers.

4. **Publish the release and author kit.** Create `service.json` with absolute `bundle`, `mdt` and `key` paths, an `endpoint` for authors, and `nodes` mapping every target key to its worker connection. Each connection is an object with `host`, `port`, `user`, and `hostKey` in `ssh-ed25519 <base64>` form. Set `packageKind` for a subset release. Then publish to a fresh service directory.

   ~~~text
   python ModRuntime/Packaging/Service.py publish service.json <service-release-directory>
   ~~~

   Publication checks the matching release, SDK and signing identity across all required nodes. Distribute only `Author/` from the service output. It contains the two Editor plugins, native headers and the service binding. Build the author kit for the Editor platform and BuildId used by its recipients. Keep the service catalog, node data and signing keys private. For a signing-key rotation, prepare and publish a matching game and author service release.

For native packages, approve the source and enable native execution in the game. The service builds target libraries from the SDK's C ABI and checks the target image and allowed system imports. For a Mac game requiring same-Team-ID library validation, set `macTeamId` on the node. Run the signing service on a Mac with `mbt` and `macSigning` configured with `team`, the signing certificate fingerprint `identity` and the `approvals` JSON path. The approval file maps source snapshot digests to target names and approved ad hoc image SHA-256 digests. Sign and notarize the staged game using the publisher's release process. [Apple library validation](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.security.cs.disable-library-validation)

## Package format and compatibility

`.mod` is a single Ed25519-signed UMFMOD v5 archive. It carries one logical manifest with the Mod identity, version, package namespace, lifecycle and extension declarations. A signed index binds the game release and digests for each target's cooked content, registry information, shader artifacts and optional native library. Each target shares the same Mod ID and declaration. Extension manifest versions are independent of the archive version.

The loader verifies the signature and payload integrity and requires an exact platform and architecture match in the declared kind. The host release must agree on the game release, engine, SDK contracts, base registry and Cook profile. Archives from older formats and incompatible targets are rejected. Publisher output includes all required payloads. A missing exact host payload is incompatible. Keep unencrypted cooked content in the Mod's own package root. Root and package-path collisions fail admission.

## Install and load

Preserve the Stage's `ModRuntimeRelease.json` as the game's release identity and public signing key. Keep it beside the actual executable on Windows and Linux, and in `Contents/Resources` in the signed Mac app. Install top-level `.mod` files in the default directory for the host.

| Host | Mods directory |
| --- | --- |
| Windows and Linux | `Mods/` beside the actual game executable |
| macOS | `~/Library/Application Support/Epic/<project>/Mods/` outside the signed app |
| Windows PIE | `<project>/Binaries/Win64/Mods/`, with the matching release file in `Binaries/Win64/` |

For Windows PIE, enable **Allow Cooked Content in the Editor**. An IoStore Editor run needs `-UsePaks -UseIoStore`. To read unversioned cooked assets, add `s.AllowUnversionedContentInEditor=1` under `[ConsoleVariables]` in `Config/DefaultEngine.ini`.

Use `[ModLoader]` in `Config/DefaultGame.ini` for startup policy. Set `bLoadAtStartup=False` to disable automatic startup loading or `bWatchForChanges=False` to disable watching. The watcher can discover new packages. Use a fresh process to test a replacement revision. Host code can load a file or directory before gameplay and observe the Game Thread completion result. [Loader API](../ModRuntime/Source/Runtime/ModLoader/Public/ModLoader.h)

- Select a set using `+EnabledMods=<ModId>` and `+RequiredMods=<ModId>`. Use `bEnableAllMods=False` with an empty enable list for an empty selection. Use `+PinnedArchives=<ModId>=<archive SHA-256>` to require an exact revision.
- `+TrustedPackageSha256=<digest>` enables archive allowlisting by default when populated. Use `bEnforcePackageAllowlist=True` to require a match even on an empty list. `False` disables this check. Use the `sha256` from the packaging result.
- Set `+ExtensionGrants=<ModId>=<permission ID>` for allowed gameplay capabilities. `bAllowNativeExtensions=True` separately enables native execution on compatible Pak releases. ABI and gameplay permission checks still apply. [Trust contract](Contracts.md#trust-and-native-abi)
- For compatible peers whose registries differ, set `NetworkBaseCompatibilitySha256` to the same approved value. When needed, bind an approved equivalent Mod revision with `+GameplayReleases=<archive SHA-256>=<ReleaseId>=<compatibility SHA-256>`. [Multiplayer contract](Contracts.md#multiplayer-and-saves)

Successful packaging confirms build and archive checks. Verify actual load, extension behavior and shutdown before releasing the package. A failed or interrupted job leaves no installable result. The service requires network access and has no public enrollment or job scheduling service. A client cancellation does not guarantee immediate cancellation on the worker.
