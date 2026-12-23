<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# UnrealModFramework 文档

[项目首页](../README.zh-CN.md) · [常见问题](FAQ.zh-CN.md) · [术语表](Glossary.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

UMF 让游戏能够开放指定操作并加载兼容的 Mod。**游戏团队负责接入框架，Mod 作者则安装游戏方提供的 SDK。** 按手头的工程和角色挑一条路线开始即可。

## 从这里开始

| 我手中有 | 第一步 | 后续阅读 |
| --- | --- | --- |
| 支持 Mod 的游戏 | [安装和更新社区 Mod](GettingStarted/Player.zh-CN.md) | [发现与加载](Troubleshooting.zh-CN.md#加载) · [兼容性](Compatibility.zh-CN.md) |
| UE 游戏工程 | [开放计分板](GettingStarted/GameDeveloper.zh-CN.md) | [游戏开发者指南](GameDeveloperGuide.zh-CN.md) |
| 作者 SDK | [制作 ScoreEcho](GettingStarted/ModAuthor.zh-CN.md) | [SDK 随附的 Mod 作者指南](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md) |
| 要查的接口或配置 | [API 导读](API/README.zh-CN.md) · [生成参考](https://docs.nelaric.com/UnrealModFramework/API/) | [配置与元数据](Reference/Configuration.zh-CN.md) · [文件与工具](Reference/Tools.zh-CN.md) |
| 框架改动 | [贡献指南](../CONTRIBUTING.zh-CN.md) | [开发与 TestSuite](Development.zh-CN.md) · [编码规范](CodingStandards/README.zh-CN.md) |

游戏接入和作者教程围绕同一个例子展开。你可以用两个工程把两边都跑一遍；如果游戏发行方已经给好了 SDK 和能触发 Hook 的游戏包，直接从作者端开始就行。

## 按任务查找

- **选择版本**：[目标与限制](Compatibility.zh-CN.md) · [升级旧接入和原生 Mod](Migration.zh-CN.md)
- **设计玩法**：[API、Hook 和 Event](GameDeveloperGuide.zh-CN.md#开放能力并接入玩法) · [World 生命周期](Design.zh-CN.md#准备-world-并管理生命周期) · [存档与联机](GameDeveloperGuide.zh-CN.md#存档与多人游戏)
- **开放角色换模** · [游戏侧接入](GameDeveloperGuide.zh-CN.md#运行时绑定) · [作者资源路径与权限](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md#mod-作者的资源约定) · [排查换模未生效](Troubleshooting.zh-CN.md#玩法)
- **制作内容**：[蓝图行为](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#创建-mod-行为蓝图) · [WASM C++](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#wasm) · [Lua 脚本](../UnrealPlugins/ModExtensions_Lua/README.zh-CN.md) · [资产与挂载根](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#资产与身份) · [依赖与服务](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#声明并绑定扩展)
- **发行游戏**：[来源与权限](Security.zh-CN.md) · [配置发行扩展](GameDeveloperGuide.zh-CN.md#可选的发行扩展) · [发布暂存游戏](Reference/Tools.zh-CN.md#发布暂存游戏)
- **理解实现**：[架构与执行](Design.zh-CN.md) · [ModTool 源码](../UnrealPlugins/ModFramework/Tools/Source/README.zh-CN.md) · [Wasmtime 依赖包](../UnrealPlugins/ModFramework/ThirdParty/Wasmtime/README.zh-CN.md) · [注释规范](Development/SourceComments.zh-CN.md)

## 选择与构建一致的文档

这里的页面对应当前检出的代码版本。如果用的是已发布版本，请先到[发行页](https://github.com/Nelaric/UnrealModFramework/releases)找到版本号，切到对应的 Git 标签再打开 `Docs/README.zh-CN.md`。具体游戏的公开接口和安装规则，以游戏发行方的 SDK 和更新说明为准。
