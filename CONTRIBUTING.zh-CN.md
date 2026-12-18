<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](CONTRIBUTING.md) | 简体中文

# 贡献指南

感谢参与 UnrealModFramework 的开发。开始前，可以先按改动范围翻一下对应的文档：

| 改动方向 | 建议先读 |
| --- | --- |
| 游戏接入、运行时或公开接口 | [仓库结构](Docs/Development.zh-CN.md#仓库结构) · [设计](Docs/Design.zh-CN.md) · [API](Docs/API/README.zh-CN.md) · [安全](Docs/Security.zh-CN.md) |
| SDK 或构建工具 | [ModTool 源码](UnrealPlugins/ModFramework/Tools/Source/README.zh-CN.md) · [文件与命令](Docs/Reference/Tools.zh-CN.md) · [作者流程](Docs/GettingStarted/ModAuthor.zh-CN.md) |
| 文档 | [阅读路线](Docs/README.zh-CN.md) · [文档约定](Docs/Development.zh-CN.md#文档约定) · [注释规范](Docs/CodingStandards/README.zh-CN.md) |

设计上优先使用通用约定，把游戏特有的策略留在游戏侧。改动公开接口时，要写明对现有 SDK、归档、存档和联机双方的影响。改动文档时保留原有署名声明，并同步更新中英文两边。

## 反馈问题或提出改动

提新 Issue 前先搜一下是否已有重复记录。报 Bug 请附上预期与实际行为、复现步骤、UE 版本、平台和构建目标；提新功能建议时，说明对应的游戏侧或作者侧使用流程，以及打算放在哪个组件里。小修复或文档勘误可以直接提 PR。[Issue 列表](https://github.com/Nelaric/UnrealModFramework/issues) · [Issue 模板](https://github.com/Nelaric/UnrealModFramework/issues/new/choose)

## 分支与命名

每个分支只做一件事。外部贡献者先 fork 仓库，再从 fork 向 `main` 提 PR。

- **分支名**：`<前缀>/<小写短横线名称>`，例如 `docs/clarify-sdk-installation`
- **提交与 PR 标题**：`<前缀>: <英文摘要>` 或 `<前缀>(<范围>): <英文摘要>`，例如 `docs: clarify SDK installation`；范围小写，摘要以小写英文动词开头
- **可用前缀**：`feat`、`fix`、`docs`、`style`、`refactor`、`perf`、`test`、`build`、`ci`、`chore`、`revert`

GitHub 上同步上游产生的双父提交，沿用 `Merge branch 'main' into <current PR source branch>` 即可。

## 提交审阅

[构建环境](Docs/Development.zh-CN.md#准备环境并构建) · [运行 TestSuite](Docs/Development.zh-CN.md#运行-testsuite) · [本地检查](Docs/Development.zh-CN.md#运行本地检查) · [编码规范](Docs/Development.zh-CN.md#编码规范)

按 PR 模板写清改动内容、关联 Issue、对公共契约或发行的影响、风险与例外情况，并列出跑过的检查及覆盖范围。改了文本文件请跑一遍 `python Scripts/check_text.py`；如果影响到自动生成的 API 文档，安装 Doxygen 1.18.0 并运行 `python Scripts/run_doxygen.py`；改动运行时或构建逻辑时，附上测试用的引擎版本、构建目标和结果。细节见[构建及编码细则](Docs/Development.zh-CN.md)。

PR 必须通过 **CI Result** 检查。若 GitHub 提示需要工作流审批，维护者需在检查开始前[审查改动并在 PR 页面批准运行](Docs/Development.zh-CN.md#执行-ci-并验收发行)。所有评审意见处理完毕、获得最后一次推送者以外的维护者批准后，采用 Squash Merge 合并。

不要把本地配置、生成产物、缓存或凭据提交进仓库。新增大型二进制文件或引入 Git LFS 前，请先和维护者确认存储、访问方式与许可要求，同时保留原有许可证和署名信息。[版权声明](NOTICE.md)
