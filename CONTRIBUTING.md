<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](CONTRIBUTING.zh-CN.md)

# Contributing

Thanks for helping out with UnrealModFramework. Pick the docs below that match the area you are changing.

| Changing | Read first |
| --- | --- |
| Game integration, runtime, or public interfaces | [Repository map](Docs/Development.md#repository-map) · [Design](Docs/Design.md) · [API](Docs/API/README.md) · [Security](Docs/Security.md) |
| SDK or build tools | [ModTool source](UnrealPlugins/ModFramework/Tools/Source/README.md) · [Files and commands](Docs/Reference/Tools.md) · [Author workflow](Docs/GettingStarted/ModAuthor.md) |
| Documentation | [Reader paths](Docs/README.md) · [Documentation conventions](Docs/Development.md#documentation-conventions) · [Commenting standards](Docs/CodingStandards/README.md) |

Favor general conventions over game-specific rules—keep game policy on the game side. When changing an interface, note how it affects existing SDKs, archives, saves, and multiplayer peers. Keep attribution intact, and update both English and Chinese docs together.

## Report or propose a change

Check existing issues before opening a new one. For bug reports, include expected vs. actual behavior, reproduction steps, UE version, platform, and build target. For feature proposals, outline the game or author workflow along with the component that would own it. Small fixes and doc typos can go straight to a PR. [Issues](https://github.com/Nelaric/UnrealModFramework/issues) · [Issue forms](https://github.com/Nelaric/UnrealModFramework/issues/new/choose)

## Branches and naming

Keep each branch focused on one change. External contributors should fork the repo and open a PR against `main`.

- **Branch names**: `<prefix>/<lowercase-kebab-case>` (for example, `docs/clarify-sdk-installation`)
- **Commit and PR titles**: `<prefix>: <English summary>` or `<prefix>(<scope>): <English summary>` (for example, `docs: clarify SDK installation`), with a lowercase scope and a summary starting with a lowercase English verb
- **Allowed prefixes**: `feat`, `fix`, `docs`, `style`, `refactor`, `perf`, `test`, `build`, `ci`, `chore`, `revert`

GitHub two-parent sync commits may use `Merge branch 'main' into <current PR source branch>`.

## Submit for review

[Set up a build](Docs/Development.md#set-up-and-build) · [Run TestSuite](Docs/Development.md#run-testsuite) · [Local checks](Docs/Development.md#run-the-local-checks) · [Coding standards](Docs/Development.md#coding-standards)

Fill out the PR template with what changed, any related issue, impact on public contracts or releases, known risks, and exceptions, plus which checks you ran and any gaps. Run `python Scripts/check_text.py` after editing text files. If your change touches generated API docs, install Doxygen 1.18.0 and run `python Scripts/run_doxygen.py`. For runtime or build changes, note the engine version, target, and test outcome. See [Development](Docs/Development.md) for details.

The required **CI Result** check must pass. If GitHub asks for workflow approval, a maintainer has to [review the diff and approve the run on the PR](Docs/Development.md#run-ci-and-qualify-a-release) before checks start. Resolve review comments, get approval from a maintainer other than the last pusher, and squash-merge.

Do not commit local configs, build artifacts, caches, or credentials. Check with a maintainer about storage, access, and licensing before adding large binaries or enabling Git LFS, and leave license headers and attribution intact. [Notices](NOTICE.md)
