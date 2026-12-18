<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# ModWASM 使用的 Wasmtime

游戏静态链接 [Wasmtime 48.0.11 C API](https://github.com/bytecodealliance/wasmtime/releases/tag/v48.0.11)。作者端的 WASI SDK 产出标准 wasm32 模块，各支持目标上的 `ModWASM` 都会用 Cranelift 把它编成 Pulley 字节码，再交给 Pulley 解释执行。链接这份依赖不会给 Mod 开放任何 WASI 导入。

## 随包依赖

Git 直接跟踪每个目标的头文件、静态库、许可证和 `.sha256` 回执。仓库检出和 Full 发行包里带全六套，单平台包只带本平台那一套。游戏和 Editor 构建直接用对应架构的包，不需要另下 Wasmtime、装 Rust 工具链或配 Git LFS。

| UE 平台 | 架构 | WASMTIME_TARGET | 本目录下安装位置 |
| --- | --- | --- | --- |
| Win64 | x64 | Windows-x64 | `Win64/` |
| Linux | x64 | Linux-x64 | `Linux/` |
| Mac | x64 | Darwin-x64 | `Mac-x64/` |
| Mac | arm64 | Darwin-arm64 | `Mac-arm64/` |
| Android | arm64-v8a | Android-arm64 | `Android/arm64-v8a/` |
| iOS / iPadOS 真机 | arm64 | IOS-arm64 | `IOS-arm64/` |

## 更新依赖包

缺文件时维护者可以直接从 Git 还原。如果要重新生成某套包，用 CMake 3.20+ 在仓库根目录跑 [Setup.cmake](Setup.cmake)，目标名按上表填（比如 Linux x64）：

~~~sh
cmake -DWASMTIME_TARGET=Linux-x64 -P UnrealPlugins/ModFramework/ThirdParty/Wasmtime/Setup.cmake
~~~

[Packages.txt](Packages.txt) 锁定了[官方发行资产](https://github.com/bytecodealliance/wasmtime/releases/expanded_assets/v48.0.11)的下载地址和 SHA-256。离线环境下，把原始压缩包按原文件名放进同级 `.cache/` 目录即可。脚本会先验哈希再解压，把完整头文件、静态库和许可证一起放好，并把源压缩包和已安装文件的哈希记入 `.sha256`（包已经完整时会直接复用）。刷新后的包和回执一起提交，`.cache/` 不进 Git 也不进插件发行包。

### Android

使用官方 Android ARM64 C API，游戏只链接 `libwasmtime.a`。ELF 加载段对齐在最终 UE 共享库链接时决定，UE 的 Android 工具链会加上 `-z max-page-size=16384`。如果用自定义工具链，参考 [Android 16 KB 页面大小指南](https://developer.android.com/guide/practices/page-sizes)：NDK r28+ 默认 16 KB 对齐，旧版 NDK 需在最终链接加上 `-Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384`，打未压缩原生库包时也要保持 16 KB 对齐。

### iOS 真机

随包的真机归档是在 [GitHub 托管的 macOS runner](https://github.com/Nelaric/UnrealModFramework/actions/runs/48949417082) 上编出来的。重编需要一台带 Xcode iPhoneOS SDK 的 macOS 机器、`PATH` 里有 CMake，以及通过 rustup 装好 [`aarch64-apple-ios`](https://doc.rust-lang.org/rustc/platform-support/apple-ios.html) 目标的 Rust 1.95.0：

~~~sh
cmake -DWASMTIME_TARGET=IOS-arm64 -P UnrealPlugins/ModFramework/ThirdParty/Wasmtime/Setup.cmake
~~~

[BuildIOS.cmake](BuildIOS.cmake) 基于发行版的[含 vendored 依赖源码包](https://github.com/bytecodealliance/wasmtime/blob/v48.0.11/ci/build-src-tarball.sh)以 Cargo `--frozen` 模式构建，只编带 `cranelift,pulley` 特性的真机静态库，取用 [C API 构建脚本](https://github.com/bytecodealliance/wasmtime/blob/v48.0.11/crates/c-api/build.rs)生成的头文件，并复制发行许可证。最低部署目标是 iOS 15.0；Cargo 构建脚本跑在 Mac 宿主机上，真机工具配置只在准备阶段生效。不支持模拟器。

## 构建行为

UBT 按目标架构直接挑对应的包，不会联网下载、不会扫已安装的 Mod，也不会暂存 Wasmtime 动态库。文件缺失或过期会直接中断构建，从 Git 还原目录或重装插件即可。不管是自带包还是手动覆盖，都必须是开启了 `WASMTIME_FEATURE_CRANELIFT` 与 `WASMTIME_FEATURE_PULLEY` 的 Wasmtime 48.0.11，不存在原生 JIT 或 AOT 回退。

- 想改用自己准备好的 C API，在构建环境里设 `WASMTIME_ROOT`，指向包含 `include/wasmtime.h` 和 `lib/wasmtime.lib`（MSVC）或 `lib/libwasmtime.a`（其他目标）的绝对路径，并且要和本次构建的游戏目标一一匹配。
- 如果故意要在不带 WASM 执行的模式下构建，设置 `UMF_WITH_WASMTIME=0`——这样所有 WASM 程序在准备阶段都会失败。不设置或设为 `1` 时，必须提供受支持的目标和可用依赖。
