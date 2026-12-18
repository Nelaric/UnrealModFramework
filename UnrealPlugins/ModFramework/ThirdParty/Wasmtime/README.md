<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# Wasmtime for ModWASM

The game statically links the [Wasmtime 48.0.11 C API](https://github.com/bytecodealliance/wasmtime/releases/tag/v48.0.11).
The mod author's WASI SDK produces a standard wasm32 module. On each configured
target ModWASM uses Cranelift to compile that module to Pulley bytecode and
executes it with the Pulley interpreter. Preparing the game dependency grants
no WASI imports.

## Bundled packages

Git tracks the headers, static library, license and `.sha256` receipt for each
target. The checkout and Full distribution include all six packages. A single-platform distribution includes its matching target only. Game and Editor builds
use the package for the target architecture directly. No separate Wasmtime
download, Rust toolchain or Git LFS client is needed.

| UE platform | Architecture | WASMTIME_TARGET | Installation under this directory |
| --- | --- | --- | --- |
| Win64 | x64 | Windows-x64 | `Win64/` |
| Linux | x64 | Linux-x64 | `Linux/` |
| Mac | x64 | Darwin-x64 | `Mac-x64/` |
| Mac | arm64 | Darwin-arm64 | `Mac-arm64/` |
| Android | arm64-v8a | Android-arm64 | `Android/arm64-v8a/` |
| iOS / iPadOS device | arm64 | IOS-arm64 | `IOS-arm64/` |

## Refresh a package

Maintainers can restore missing files from Git. To regenerate a package, run
[Setup.cmake](Setup.cmake) from the repository root with CMake 3.20 or later.
Select the target from the table, for example

```sh
cmake -DWASMTIME_TARGET=Linux-x64 -P UnrealPlugins/ModFramework/ThirdParty/Wasmtime/Setup.cmake
```

[Packages.txt](Packages.txt) pins the URL and SHA-256 from the
[official release assets](https://github.com/bytecodealliance/wasmtime/releases/expanded_assets/v48.0.11).
For offline setup, place the original archive under `.cache/` beside this file with its
release filename. Setup verifies the archive before extraction. It publishes the
complete include tree, static library and license together and records the source
archive and installed file hashes in `.sha256`. An intact package is reused.
Commit each refreshed package together with its receipt. The `.cache/` directory
stays out of Git and the plugin distribution.

### Android

The package uses the official Android ARM64 C API. Only `libwasmtime.a`
is linked into the game. ELF load segment alignment applies at the final UE
shared library link. UE's Android toolchain sets `-z max-page-size=16384`.
For custom toolchains, follow the [Android 16 KB page size guide](https://developer.android.com/guide/practices/page-sizes).
NDK r28 and newer default to 16 KB alignment. With older NDKs, use
`-Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384` at the final link
and preserve 16 KB alignment when packaging uncompressed native libraries.

### iOS device

The bundled device archive was built on a [GitHub-hosted macOS runner](https://github.com/Nelaric/UnrealModFramework/actions/runs/48949417082).
To regenerate it, use a macOS runner with Xcode's iPhoneOS SDK, CMake on `PATH`, and Rust 1.95.0
with [`aarch64-apple-ios`](https://doc.rust-lang.org/rustc/platform-support/apple-ios.html)
already available through rustup.

```sh
cmake -DWASMTIME_TARGET=IOS-arm64 -P UnrealPlugins/ModFramework/ThirdParty/Wasmtime/Setup.cmake
```

[BuildIOS.cmake](BuildIOS.cmake) uses the release's
[vendored source archive](https://github.com/bytecodealliance/wasmtime/blob/v48.0.11/ci/build-src-tarball.sh)
and Cargo's frozen mode. It builds only the device static library with
`cranelift,pulley`, uses the [C API build script's generated headers](https://github.com/bytecodealliance/wasmtime/blob/v48.0.11/crates/c-api/build.rs)
and copies the release license. The deployment target is iOS 15.0. Cargo's
build scripts run on the Mac. The device tool settings apply only during
preparation. Simulator targets are unsupported.

## Build behavior

UBT selects the package for each target architecture. It never downloads dependencies,
searches installed mods or stages a Wasmtime dynamic library. A missing or stale
package stops the build. Restore the target directory from Git or reinstall
the plugin if its files are missing. Both bundled packages and
overrides require Wasmtime 48.0.11 with `WASMTIME_FEATURE_CRANELIFT` and
`WASMTIME_FEATURE_PULLEY`. There is no fallback to native JIT or AOT execution.

- To use an existing C API for the target, set `WASMTIME_ROOT` in the build process
  to its absolute directory containing `include/wasmtime.h` and `lib/wasmtime.lib`
  (MSVC) or `lib/libwasmtime.a` (other targets). Supply matching headers and
  library for the single game target selected for the build.
- To deliberately build without WASM execution, set `UMF_WITH_WASMTIME=0` in the build
  process. Wasm programs then fail preparation. Leaving the variable unset or
  setting it to `1` requires a supported target and a usable dependency.
