<!-- Copyright (c) 2026 Nelaric Contributors -->

# Copyright Notice

Project-authored files in this repository, including strict JSON descriptors that cannot contain comments, are Copyright (c) 2026 Nelaric Contributors unless a file states otherwise. Generated files and unmodified third-party material retain their own attribution. The coding standards and checks were adapted from Nelaric Unreal Gameplay at commit `d976a66fc2e41dee11d605af5b387ed290453d6b`.

The libclang C API headers under `UnrealPlugins/ModFramework/Tools/ThirdParty/clang` are from LLVM 18.1.8 and retain the Apache License 2.0 with LLVM Exceptions. Their complete license is in that directory. The [libclang 21.1.8 binaries](https://pypi.org/project/libclang-ng/21.1.8.2/) and Clang 21 resource headers under `UnrealPlugins/ModFramework/Tools/ThirdParty/libclang` retain their LLVM license and the resource package copyright notices under `licenses/`. The two macOS libraries have architecture suffixes so both can use the same resource directory.

The [CMake 4.4.5](https://github.com/Kitware/CMake/releases/tag/v4.4.5) command-line binaries and selected compiler detection and build modules under `UnrealPlugins/ModFramework/Tools/ThirdParty/CMake` come from Kitware's portable packages. Each host directory retains the BSD 3-Clause license and contributor list under `doc/cmake/` and the bundled notices under `share/cmake-4.4/Licenses/`. The macOS executable is universal.

The Taskflow C++ headers under `UnrealPlugins/ModFramework/Tools/ThirdParty/taskflow` are from Taskflow v4.0.0 and retain the MIT license in that directory.

The Wasmtime C API headers and static libraries under `UnrealPlugins/ModFramework/ThirdParty/Wasmtime` come from [Wasmtime 48.0.11](https://github.com/bytecodealliance/wasmtime/releases/tag/v48.0.11). Each platform directory includes the upstream Apache License 2.0 with LLVM Exceptions. The iOS device library is built from the pinned source release. The other targets use the published C API packages.
