<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](CONTRIBUTING.zh-CN.md)

# Contributing

1. Search existing reports and use the issue form for bugs and proposals. Include the expected and actual behavior, reproduction and the relevant UE version, platform and target. For a new capability, describe the game or author workflow and the component that should own it. Documentation corrections and small fixes may go directly to review. [Issues](https://github.com/Nelaric/UnrealModFramework/issues) · [Issue forms](https://github.com/Nelaric/UnrealModFramework/issues/new/choose)
2. Work in a focused branch. External contributors fork the repository and open a PR from their fork to `main`. Use `<prefix>/<lowercase-kebab-case>` for branches and `<prefix>: <English summary>` or `<prefix>(<scope>): <English summary>` for commits and PR titles. Start the summary with a lowercase English verb. Use a lowercase scope. For example, use branch `docs/clarify-sdk-installation` and title `docs: clarify SDK installation`. The naming check defines the allowed prefixes and the GitHub synchronization-merge exception. [Naming rules](Scripts/check_git_naming.py)
3. Follow the project and applicable Epic standards. Use the PR template to explain the change, related issue, public contract or release impact, risks and exceptions. Report the checks you ran and the checks you could not run. Keep review focused on the affected capabilities. [Coding standards](Docs/CodingStandards.md) · [Development workflow](Docs/DevelopmentWorkflow.md) · [PR template](.github/pull_request_template.md)
4. Satisfy the required branch checks and review rules. Resolve review threads, obtain maintainer approval from someone other than the last pusher, and use squash merge. [Main ruleset](.github/rulesets/protect-main.json)

Keep local configuration, generated files, caches and credentials out of commits. Coordinate storage, access and licensing with a maintainer before adding large binary files or introducing Git LFS tracking. Preserve license text and attribution. [Notices](NOTICE.md)
