<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文 <img src="Docs/Assets/Logo.png" alt="UnrealModFramework 标志" align="right" width="26%">

# UnrealModFramework

[![版本](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fapi.github.com%2Frepos%2FNelaric%2FUnrealModFramework%2Fproperties%2Fvalues&query=%24%5B0%5D.value&label=version&color=blue)](https://github.com/Nelaric/UnrealModFramework/custom-properties)
[![UE 5.6.1+](https://img.shields.io/badge/UE-5.6.1%2B-313131?logo=unrealengine&logoColor=white)](#环境与项目状态)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![PRs welcome](https://img.shields.io/badge/PRs-welcome-brightgreen.svg)](CONTRIBUTING.zh-CN.md)
[![发行版本](https://img.shields.io/github/v/release/Nelaric/UnrealModFramework?include_prereleases&display_name=tag)](https://github.com/Nelaric/UnrealModFramework/releases)

UnrealModFramework（UMF）是一套面向 Unreal Engine 的插件与构建工具，用于给游戏接入 Mod 支持。游戏团队决定开放哪些扩展点，Mod 作者在独立 UE 工程里使用游戏专属 SDK 进行开发，玩家直接安装对应的 `.mod` 文件即可。

[游戏接入入门](Docs/GettingStarted/GameDeveloper.zh-CN.md) · [制作第一个 Mod](Docs/GettingStarted/ModAuthor.zh-CN.md) · [安装社区 Mod](Docs/GettingStarted/Player.zh-CN.md) · [文档首页](Docs/README.zh-CN.md) · [常见问题](Docs/FAQ.zh-CN.md)

## 适合谁用

- **游戏团队**：在 UE C++ 工程中接入 `ModFramework`。同一份 C++ 和蓝图声明会同时生成宿主绑定与作者 SDK；从哪里发现 Mod、授予什么权限、何时参与玩法，都由游戏方自己控制。
- **Mod 作者**使用游戏方提供的 SDK 和对应的编辑器即可开发。可以组合使用蓝图行为、UE 资产和编译到 WebAssembly（WASM）的 C++20 代码。游戏开启 [Lua 支持](UnrealPlugins/ModExtensions_Lua/README.zh-CN.md)后，还可以编写 Lua 脚本。
- **玩家**可以在已接入 UMF 的游戏中[安装和更新社区 Mod](Docs/GettingStarted/Player.zh-CN.md)。本地安装只需兼容的 `.mod` 文件。

### 框架提供哪些能力

- 调用带类型的游戏 API，通过同步 Hook 介入游戏操作，或订阅 Event。
- 往内容槽里登记资产，在允许的锚点应用 World Patch，并在同一个 World 内共享服务。启用可选插件 [ModExtensions_Convenience](UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md) 后，游戏 C++ 可以在对象创建时绑定资源或添加锚点，World 就绪后也能接入。
- 支持本地打包、选择版本和校验归档。如果需要账号、下载、导入、配置方案和发布功能，可以按需装上同级插件 `ModExtensions_Distribution`。

## 同一项操作，两个工程

下面用一个小例子说明：游戏里的 Actor `AScoreBoard` 开放了读分接口，并只放开了改分操作的 Post 阶段。

~~~cpp
MOD_EXPORT_API()
int32 GetScore() const;

MOD_EXPORT_HOOK(NoPre, NoOn)
int32 ChangeScore(int32 Delta);
~~~

WASM Mod 直接继承 SDK 生成的 `UScoreBoardModBehavior`。玩法调用 `ChangeScore` 后，这段覆写会从同一个 Actor 上读取更新后的分数：

~~~cpp
void Hook_PostChangeScore() override
{
    UE_LOG(LogTemp, Log, TEXT("ScoreEcho score=%d"), GetScore());
}
~~~

## 快速开始

1. **游戏侧**：按[接入教程](Docs/GettingStarted/GameDeveloper.zh-CN.md)装好插件、开放计分板并构建 Editor 目标，然后在关卡编辑器里点击 **Mod → 生成 Mod SDK**。
2. **作者侧**：建一个空工程，按教程[制作 ScoreEcho](Docs/GettingStarted/ModAuthor.zh-CN.md)，装上游戏 SDK 后点击 **打包Mod**。写 C++ Mod 需要 SDK 自带的 WASM 头文件和编译器；制作蓝图 Mod 要求 SDK 与游戏两边的行为类型匹配。资产打包方式由游戏开发者生成 SDK 时决定。
3. **回到游戏**：安装 `Saved/PackagedMods/` 下生成的包，重启游戏并触发分数变化。遇到问题可查[故障排查](Docs/Troubleshooting.zh-CN.md)。

## 环境与项目状态

UMF 目前处于 Beta 阶段，以 UE 5.6.1 作为开发基线；更高版本的引擎属于后续支持目标，需要单独验收。SDK 必须和游戏发行版及具体的 Editor 构建严格对应。如果使用已发布版本，请到 [Releases](https://github.com/Nelaric/UnrealModFramework/releases) 找到对应的 Git 标签查看文档；分支上的文档只反映当前分支的代码。

支持的游戏目标平台包括 Windows、Linux x64，macOS x64 和 ARM64，以及 Android、iOS/iPadOS ARM64 真机。纯程序包可以在具备相应执行器的兼容目标间通用。资产默认按目标平台 Cook。游戏开发者可以启用实验性的跨平台 Mod 功能，面向 Windows、Linux x64 和 macOS、iOS、Android ARM64。详见[兼容性与限制](Docs/Compatibility.zh-CN.md)和[迁移](Docs/Migration.zh-CN.md)。

## 文档导航

| 我希望 | 从这里开始 |
| --- | --- |
| 了解 UMF | [术语表](Docs/Glossary.zh-CN.md) · [框架设计](Docs/Design.zh-CN.md) |
| 接入并发行游戏 | [游戏开发者指南](Docs/GameDeveloperGuide.zh-CN.md) · [配置](Docs/Reference/Configuration.zh-CN.md) |
| 制作或分发 Mod | [SDK 随附的 Mod 作者指南](UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md) |
| 查阅接口 | [API 参考](Docs/API/README.zh-CN.md) · [文件与工具](Docs/Reference/Tools.zh-CN.md) |
| 参与框架开发 | [框架开发指南](Docs/Development.zh-CN.md) · [贡献指南](CONTRIBUTING.zh-CN.md) |

## 安全性

UMF 默认允许加载兼容的社区 Mod，包括蓝图和 Cooked 资产。Wasmtime/Pulley 限制了 WASM 可导入的接口，UE 加载资产和执行蓝图的过程则在沙箱之外。请从可信来源安装 Mod。需要审批的游戏应在加载前自行实施。详见[信任与权限](Docs/Security.zh-CN.md)。

## 社区与许可

遇到问题可以先在 [Issues](https://github.com/Nelaric/UnrealModFramework/issues) 里搜索，或直接[提交报告](https://github.com/Nelaric/UnrealModFramework/issues/new/choose)。提交改动与审阅流程见[贡献指南](CONTRIBUTING.zh-CN.md)。

除另有说明外，本仓库原创内容采用 MIT 许可证；Unreal Engine 及第三方组件沿用各自的条款。[许可证](LICENSE) · [版权与第三方声明](NOTICE.md)
