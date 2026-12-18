<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](CONTRIBUTING.md) | 简体中文

# 贡献指南

感谢参与 UnrealModFramework 开发。可从受改动影响的流程开始阅读。

| 改动方向 | 建议先读 |
| --- | --- |
| 游戏接入、运行时或公开接口 | [仓库结构](Docs/Development.zh-CN.md#仓库结构) · [设计](Docs/Design.zh-CN.md) · [API](Docs/API/README.zh-CN.md) · [安全](Docs/Security.zh-CN.md) |
| SDK 或构建工具 | [ModTool 源码](UnrealPlugins/ModFramework/Tools/Source/README.zh-CN.md) · [文件与命令](Docs/Reference/Tools.zh-CN.md) · [作者流程](Docs/GettingStarted/ModAuthor.zh-CN.md) |
| 文档 | [阅读路线](Docs/README.zh-CN.md) · [文档约定](Docs/Development.zh-CN.md#文档约定) · [注释规范](Docs/CodingStandards/README.zh-CN.md) |

优先选择可复用的约定。将游戏专属策略留在游戏侧。修改接口时说明对已有 SDK、归档、存档及联机双方的影响。保留归属声明并同步更新中英文文档。

## 反馈问题或提出改动

先搜索已有报告。报告缺陷时，提供预期和实际行为、复现步骤、UE 版本、平台及目标。提出新能力时，说明游戏方或作者的流程及负责组件。小型修复和文档纠错可直接提交审阅。 [Issue 列表](https://github.com/Nelaric/UnrealModFramework/issues) · [Issue 模板](https://github.com/Nelaric/UnrealModFramework/issues/new/choose)

## 分支与命名

使用职责单一的分支。外部贡献者先 fork 仓库，再从 fork 向 `main` 提交 PR。分支用 `<前缀>/<小写短横线名称>`，提交和 PR 标题用 `<前缀>: <英文摘要>` 或 `<前缀>(<范围>): <英文摘要>`。范围使用小写，摘要以小写英文动词开头。允许的前缀为 `feat`、`fix`、`docs`、`style`、`refactor`、`perf`、`test`、`build`、`ci`、`chore` 和 `revert`。示例分支为 `docs/clarify-sdk-installation`，标题为 `docs: clarify SDK installation`。有两个父提交的 GitHub 同步合并可使用 `Merge branch 'main' into <current PR source branch>`。

## 提交审阅

[构建环境](Docs/Development.zh-CN.md#准备环境并构建) · [运行 TestSuite](Docs/Development.zh-CN.md#运行-testsuite) · [本地检查](Docs/Development.zh-CN.md#运行本地检查) · [编码规范](Docs/Development.zh-CN.md#编码规范)

使用 PR 模板说明改动、相关 Issue、对公共契约或发行的影响、风险和例外。记录实际执行的检查及相关限制。文本变更运行 `python Scripts/check_text.py`。影响生成 API 文档时，安装 Doxygen 1.18.0 并运行 `python Scripts/run_doxygen.py`。变更运行时或构建时，记录引擎、目标和验证结果。 [构建及编码细则](Docs/Development.zh-CN.md)

通过必需的 **CI Result** 检查。若 GitHub 要求审批，维护者须在检查开始前[审查变更并在 PR 页面批准工作流](Docs/Development.zh-CN.md#执行-ci-并验收发行)。解决审阅讨论，并由最后推送者之外的维护者批准，使用 Squash Merge 合并。

提交中不得包含本地配置、生成产物、缓存或凭据。加入大型二进制文件或引入 Git LFS 跟踪前，与维护者确认存储、访问和许可。保留许可证及归属信息。 [版权声明](NOTICE.md)
