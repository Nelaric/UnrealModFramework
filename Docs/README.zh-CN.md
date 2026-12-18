<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# UnrealModFramework 文档

[项目首页](../README.zh-CN.md) · [常见问题](FAQ.zh-CN.md) · [术语表](Glossary.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

UMF 让游戏开放指定操作并加载兼容的 Mod。**游戏团队接入框架，Mod 作者安装游戏方提供的 SDK。** 请根据手中的工程和工具选择路线。

## 从这里开始

| 我手中有 | 第一步 | 后续阅读 |
| --- | --- | --- |
| 想玩的游戏 | [了解接入前提](FAQ.zh-CN.md) | 按发行方规则安装。[发现与审批](Troubleshooting.zh-CN.md#加载) |
| UE 游戏工程 | [开放计分板](GettingStarted/GameDeveloper.zh-CN.md) | [游戏开发者指南](GameDeveloperGuide.zh-CN.md) |
| 作者 SDK | [制作 ScoreEcho](GettingStarted/ModAuthor.zh-CN.md) | [SDK 随附的 Mod 作者指南](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md) |
| 待查的接口或配置 | [API 导读](API/README.zh-CN.md) · [生成参考](https://docs.nelaric.com/UnrealModFramework/API/) | [配置与元数据](Reference/Configuration.zh-CN.md) · [文件与工具](Reference/Tools.zh-CN.md) |
| 框架改动 | [贡献指南](../CONTRIBUTING.zh-CN.md) | [开发与 TestSuite](Development.zh-CN.md) · [编码规范](CodingStandards/README.zh-CN.md) |

两篇入门教程使用同一项示例操作。可用两个工程走完两条路线。如果发行方已提供对应 SDK 和能触发 Hook 的游戏，可直接从作者端开始。

## 按任务查找

- **选择版本**可查阅[目标与限制](Compatibility.zh-CN.md)，或[升级旧接入和原生 Mod](Migration.zh-CN.md)。
- **设计玩法**可查阅 [API、Hook 和 Event](GameDeveloperGuide.zh-CN.md#开放能力并接入玩法)、[World 生命周期](Design.zh-CN.md#准备-world-并管理生命周期)、[存档与联机](GameDeveloperGuide.zh-CN.md#存档与多人游戏)。
- **制作内容**可查阅[蓝图行为](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#创建-mod-行为蓝图)、[WASM C++](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#wasm)、[资产与挂载根](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#资产与身份)、[依赖与服务](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#声明并绑定扩展)。
- **发行游戏**可查阅[归档审批与授权](Security.zh-CN.md)、[配置发行扩展](GameDeveloperGuide.zh-CN.md#可选的发行扩展)、[发布暂存游戏](Reference/Tools.zh-CN.md#发布暂存游戏)。
- **理解实现**可查阅[架构与执行](Design.zh-CN.md)、[ModTool 源码](../UnrealPlugins/ModFramework/Tools/Source/README.zh-CN.md)、[Wasmtime 依赖包](../UnrealPlugins/ModFramework/ThirdParty/Wasmtime/README.zh-CN.md)及[注释规范](Development/SourceComments.zh-CN.md)。

## 选择与构建一致的文档

这些页面描述当前检出的修订。请在[发行页](https://github.com/Nelaric/UnrealModFramework/releases)找到已安装版本，切换到对应 Git 标签，打开该版本的 `Docs/README.zh-CN.md`。具体游戏的声明和安装规则以发行方 SDK 和发行说明为准。
