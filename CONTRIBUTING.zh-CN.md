<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](CONTRIBUTING.md) | 简体中文

# 贡献指南

1. 先搜索已有报告。报告缺陷时，提供预期和实际行为、复现步骤、UE 版本、平台及目标。提出新能力时，说明游戏方或作者的流程及负责组件。小型修复和文档纠错可直接提交审阅。 [Issue 列表](https://github.com/Nelaric/UnrealModFramework/issues) · [Issue 模板](https://github.com/Nelaric/UnrealModFramework/issues/new/choose)
2. 使用职责单一的分支。外部贡献者先 fork 仓库，再从 fork 向 `main` 提交 PR。分支用 `<前缀>/<小写短横线名称>`，提交和 PR 标题用 `<前缀>: <英文摘要>` 或 `<前缀>(<范围>): <英文摘要>`。范围使用小写，摘要以小写英文动词开头。允许的前缀为 `feat`、`fix`、`docs`、`style`、`refactor`、`perf`、`test`、`build`、`ci`、`chore` 和 `revert`。示例分支为 `docs/clarify-sdk-installation`，标题为 `docs: clarify SDK installation`。有两个父提交的 GitHub 同步合并可使用 `Merge branch 'main' into <current PR source branch>`。
3. 使用 PR 模板说明改动、相关 Issue、对公共契约或发行的影响、风险和例外。记录实际执行的检查及相关限制。文本变更运行 `python Scripts/check_text.py`。影响生成 API 文档时，安装 Doxygen 1.18.0 并运行 `python Scripts/run_doxygen.py`。变更运行时或构建时，记录引擎、目标和验证结果。 [构建及编码细则](Docs/Development.zh-CN.md)
4. 通过必需的 **CI Result** 检查。fork 和 Dependabot PR 在 **Fork Preflight** 通过后，需要维护者[批准引擎作业](Docs/Development.zh-CN.md#执行-ci-并验收发行)。解决审阅讨论，并由最后推送者之外的维护者批准，使用 Squash Merge 合并。

提交中不得包含本地配置、生成产物、缓存或凭据。加入大型二进制文件或引入 Git LFS 跟踪前，与维护者确认存储、访问和许可。保留许可证及归属信息。 [版权声明](NOTICE.md)
