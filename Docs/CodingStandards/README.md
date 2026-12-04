<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# UnrealModFramework Coding Standards

These standards apply to every contribution to UnrealModFramework. C++ contributions must also follow Epic Games' Unreal Engine C++ Coding Standard. If the C++ rules conflict, open an issue identifying the exact requirements before proceeding. [Epic Games' Unreal Engine C++ Coding Standard](https://dev.epicgames.com/documentation/unreal-engine/epic-cplusplus-coding-standard-for-unreal-engine)

The development baseline is Unreal Engine 5.6. The repository contains the standalone `ModRuntime` plugin, the `TestSuite` project, and the embedded sources that MDT uses to generate and build `ModDevelopmentSDKEditor` independently. The runtime, authoring editor, shared protocol, and any game-specific SDK have separate ownership and dependency boundaries. A native mod C ABI is an interoperability boundary; it does not inherit UE C++ ABI conventions.

## Standards

- [C++ style and header hygiene](Cpp.md)
- [Python coding standards](Python.md)
- [Modules and dependency boundaries](Modules.md)
- [Public API, errors, and documentation](API.md)
- [Doxygen comments](Doxygen.md)
- [Runtime, concurrency, performance, and security](Runtime.md)
- [Build scripts, tooling, and review](BuildAndReview.md)

The [copyright notice rule](BuildAndReview.md#copyright-notices) applies to every project-authored file, subject to format-specific exceptions.

**Must** is mandatory. **Should** is the default unless a pull request explains a justified exception. **May** is optional. Public API refers to declarations intended for host-game integration or mod authors, including Blueprint entry points and C ABI contracts. A second `public:` section may expose framework integration methods without making them part of the consumer API.

## Compliance and conflicts

1. Prioritize correctness and the requirements of the supported runtimes, including the supported UE version where applicable.
2. For Unreal C++ contributions, follow Epic's rules and this project's rules together. Report rule conflicts in an issue and use the formatter only where its output satisfies both standards.
3. Follow the applicable language standard for formatter settings and layout.
4. A pull request seeking an exception must identify the rule, reason, scope, and alternatives. Maintainer approval cannot override an applicable Epic requirement or settle a conflict between the standards.

These standards were adapted from [Nelaric Unreal Gameplay](https://github.com/Nelaric/nelaric-unreal-gameplay/tree/d976a66fc2e41dee11d605af5b387ed290453d6b/Docs/CodingStandards) at commit `d976a66fc2e41dee11d605af5b387ed290453d6b`. Rules specific to the source project's gameplay modules, CI services, and Git LFS storage were replaced to match this repository's structure.
