<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](CONTRIBUTING.zh-CN.md)

# Contributing

Thanks for helping improve UnrealModFramework. Start with the workflow affected by the change.

| Changing | Read first |
| --- | --- |
| Game integration, runtime or public interfaces | [Repository map](Docs/Development.md#repository-map) · [Design](Docs/Design.md) · [API](Docs/API/README.md) · [Security](Docs/Security.md) |
| SDK or build tools | [ModTool source](UnrealPlugins/ModFramework/Tools/Source/README.md) · [Files and commands](Docs/Reference/Tools.md) · [Author workflow](Docs/GettingStarted/ModAuthor.md) |
| Documentation | [Reader paths](Docs/README.md) · [Documentation conventions](Docs/Development.md#documentation-conventions) · [Commenting standards](Docs/CodingStandards/README.md) |

Prefer reusable conventions. Keep game-specific policy in the game. For an interface change describe how existing SDKs, archives, saves and multiplayer peers are affected. Preserve attribution and update the relevant language pair together.

## Report or propose a change

Search existing reports. Include expected and actual behavior, reproduction, UE version, platform and target when reporting a bug. For a capability proposal, describe the game or author workflow and its owning component. Small fixes and documentation corrections can go directly to review. [Issues](https://github.com/Nelaric/UnrealModFramework/issues) · [Issue forms](https://github.com/Nelaric/UnrealModFramework/issues/new/choose)

## Branches and naming

Work in a focused branch. External contributors fork the repository and open a PR from their fork to `main`. Use `<prefix>/<lowercase-kebab-case>` for branches and `<prefix>: <English summary>` or `<prefix>(<scope>): <English summary>` for commits and PR titles. Use a lowercase scope and start the summary with a lowercase English verb. The prefixes are `feat`, `fix`, `docs`, `style`, `refactor`, `perf`, `test`, `build`, `ci`, `chore` and `revert`. For example, use branch `docs/clarify-sdk-installation` and title `docs: clarify SDK installation`. A GitHub synchronization commit with two parents may use `Merge branch 'main' into <current PR source branch>`.

## Submit for review

[Set up a build](Docs/Development.md#set-up-and-build) · [Run TestSuite](Docs/Development.md#run-testsuite) · [Local checks](Docs/Development.md#run-the-local-checks) · [Coding standards](Docs/Development.md#coding-standards)

Explain the change, related issue, public-contract or release impact, risks and exceptions in the PR template. Report executed checks and relevant limits. Run `python Scripts/check_text.py` for text changes. For changes affecting generated API docs, install Doxygen 1.18.0 and run `python Scripts/run_doxygen.py`. Report the engine, target and result for runtime or build changes. [Build and coding details](Docs/Development.md)

Pass the required **CI Result** check. If GitHub requests approval, a maintainer must [review the changes and approve the workflow on the PR](Docs/Development.md#run-ci-and-qualify-a-release) before checks begin. Resolve review threads, obtain maintainer approval from someone other than the last pusher, and use squash merge.

Keep local configuration, generated output, caches and credentials out of commits. Coordinate storage, access and licensing with a maintainer before adding large binaries or introducing Git LFS tracking. Preserve license text and attribution. [Notices](NOTICE.md)
