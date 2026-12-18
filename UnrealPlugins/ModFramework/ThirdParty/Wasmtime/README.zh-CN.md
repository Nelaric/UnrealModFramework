<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# ModWASM 使用的 Wasmtime

游戏静态链接 [Wasmtime 48.0.11 C API](https://github.com/bytecodealliance/wasmtime/releases/tag/v48.0.11)。作者端的 WASI SDK 生成标准 wasm32 模块。各配置目标的 ModWASM 均使用 Cranelift 将模块编译为 Pulley 字节码，再由 Pulley 解释执行。准备游戏依赖不会授予 WASI 导入能力。

## 随包依赖

Git 记录各目标的头文件、静态库、许可证和 `.sha256` 回执。仓库与 Full 发行包包含全部六套，单平台包仅含对应目标。游戏及 Editor 构建直接使用对应架构的包，无需额外下载 Wasmtime、安装 Rust 工具链或 Git LFS 客户端。

| UE 平台 | 架构 | WASMTIME_TARGET | 本目录下安装位置 |
| --- | --- | --- | --- |
| Win64 | x64 | Windows-x64 | `Win64/` |
| Linux | x64 | Linux-x64 | `Linux/` |
| Mac | x64 | Darwin-x64 | `Mac-x64/` |
| Mac | arm64 | Darwin-arm64 | `Mac-arm64/` |
| Android | arm64-v8a | Android-arm64 | `Android/arm64-v8a/` |
| iOS / iPadOS 真机 | arm64 | IOS-arm64 | `IOS-arm64/` |

## 更新依赖包

维护者可从 Git 恢复缺失文件。需要重新生成时，使用 CMake 3.20 或更高版本，从仓库根目录运行 [Setup.cmake](Setup.cmake)，选择上表中的目标，例如 Linux x64。

~~~sh
cmake -DWASMTIME_TARGET=Linux-x64 -P UnrealPlugins/ModFramework/ThirdParty/Wasmtime/Setup.cmake
~~~

[Packages.txt](Packages.txt) 固定了[官方发行资产](https://github.com/bytecodealliance/wasmtime/releases/expanded_assets/v48.0.11)的地址和 SHA-256。离线时，将原始压缩包按发行文件名放在本文同级 `.cache/` 下。准备工具在解压前校验归档，一并发布完整头文件目录、静态库和许可证，并将源归档及安装文件摘要记录在 `.sha256` 中。完整的包可复用。更新后的包和回执一并提交，`.cache/` 不进入 Git 或插件发行包。

### Android

使用官方 Android ARM64 C API。游戏仅链接 `libwasmtime.a`。ELF 加载段对齐在最终 UE 共享库链接时生效。UE 的 Android 工具链设置 `-z max-page-size=16384`。定制工具链请参阅 [Android 16 KB 页面大小指南](https://developer.android.com/guide/practices/page-sizes)。NDK r28 及以上默认按 16 KB 对齐，较早的 NDK 在最终链接时使用 `-Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384`。打包未压缩原生库时也应保留 16 KB 对齐。

### iOS 真机

随包真机归档由 [GitHub 托管的 macOS 运行器](https://github.com/Nelaric/UnrealModFramework/actions/runs/48949417082)构建。重新生成需要配有 Xcode iPhoneOS SDK 的 macOS 运行器、`PATH` 上的 CMake 和 Rust 1.95.0，提前通过 rustup 准备 [aarch64-apple-ios](https://doc.rust-lang.org/rustc/platform-support/apple-ios.html)。

~~~sh
cmake -DWASMTIME_TARGET=IOS-arm64 -P UnrealPlugins/ModFramework/ThirdParty/Wasmtime/Setup.cmake
~~~

[BuildIOS.cmake](BuildIOS.cmake) 使用发行版的[含随附依赖的源码包](https://github.com/bytecodealliance/wasmtime/blob/v48.0.11/ci/build-src-tarball.sh)与 Cargo 冻结模式。仅构建启用 `cranelift,pulley` 的真机静态库，使用 [C API 构建脚本](https://github.com/bytecodealliance/wasmtime/blob/v48.0.11/crates/c-api/build.rs)生成的头文件，并复制发行许可证。部署目标为 iOS 15.0。Cargo 构建脚本运行在 Mac 上，真机工具设置仅在准备阶段生效。不支持模拟器。

## 构建行为

UBT 按目标架构选择依赖，不下载依赖、不搜索已安装 Mod，也不暂存 Wasmtime 动态库。缺失或过期的包会中止构建。可从 Git 恢复对应目录或重新安装插件。随包及自定义依赖均须为 Wasmtime 48.0.11 且具有 `WASMTIME_FEATURE_CRANELIFT` 与 `WASMTIME_FEATURE_PULLEY`。不回退到原生 JIT 或 AOT 执行。

- 使用现有目标 C API 时，在构建进程中设置 `WASMTIME_ROOT`，指向包含 `include/wasmtime.h` 和 `lib/wasmtime.lib`（MSVC）或 `lib/libwasmtime.a`（其他目标）的绝对目录。提供与本次游戏目标匹配的头文件及库。
- 若需明确关闭 WASM 执行，构建时设置 `UMF_WITH_WASMTIME=0`。WASM 程序将无法完成准备。未设置或设置为 `1` 时需要受支持的目标和可用依赖。
