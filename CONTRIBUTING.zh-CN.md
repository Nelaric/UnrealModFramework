<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](CONTRIBUTING.md) | 简体中文

# 贡献指南

1. 先搜索已有报告，按缺陷或提案选择 Issue 模板。提供预期和实际行为、复现步骤以及相关 UE 版本、平台和目标。提出新能力时，说明游戏方或作者的工作流程及应负责的组件。文档纠错和小型修复可直接提交审阅。 [Issue 列表](https://github.com/Nelaric/UnrealModFramework/issues) · [Issue 模板](https://github.com/Nelaric/UnrealModFramework/issues/new/choose)
2. 使用职责单一的分支。外部贡献者先 fork 仓库，再从 fork 向 `main` 提交 PR。分支使用 `<前缀>/<小写短横线名称>`，提交与 PR 标题使用 `<前缀>: <英文摘要>` 或 `<前缀>(<范围>): <英文摘要>`。摘要以小写英文动词开头，范围使用小写。示例分支为 `docs/clarify-sdk-installation`，标题为 `docs: clarify SDK installation`。允许的前缀及 GitHub 同步合并例外以命名检查为准。 [命名规则](Scripts/check_git_naming.py)
3. 遵循项目规范及适用的 Epic 规范。按 PR 模板说明改动、相关 Issue、公共契约或发行影响、风险及例外。报告已执行和未能执行的检查，使审阅聚焦于受影响能力。 [编码规范](Docs/CodingStandards.zh-CN.md) · [开发流程](Docs/DevelopmentWorkflow.zh-CN.md) · [PR 模板](.github/pull_request_template.md)
4. 满足分支要求的检查与审阅规则。解决审阅讨论，由最后推送者之外的维护者批准，采用 Squash Merge。 [main 规则集](.github/rulesets/protect-main.json)

提交中不得包含本地配置、生成文件、缓存或凭据。添加大型二进制文件或引入 Git LFS 跟踪前，与维护者确认存储、访问权限和许可。保留许可证文本与归属信息。 [版权声明](NOTICE.md)
