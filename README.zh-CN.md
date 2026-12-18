<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文 <img src="Docs/Assets/Logo.png" alt="UnrealModFramework 标志" align="right" width="26%">

# UnrealModFramework

[![版本](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fapi.github.com%2Frepos%2FNelaric%2FUnrealModFramework%2Fproperties%2Fvalues&query=%24%5B0%5D.value&label=version&color=blue)](https://github.com/Nelaric/UnrealModFramework/custom-properties)
[![UE 5.6.1+](https://img.shields.io/badge/UE-5.6.1%2B-313131?logo=unrealengine&logoColor=white)](#环境与项目状态)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![PRs welcome](https://img.shields.io/badge/PRs-welcome-brightgreen.svg)](CONTRIBUTING.zh-CN.md)
[![发行版本](https://img.shields.io/github/v/release/Nelaric/UnrealModFramework?include_prereleases&display_name=tag)](https://github.com/Nelaric/UnrealModFramework/releases)

UnrealModFramework（UMF）由 Unreal Engine 插件和构建工具组成。游戏团队选择开放哪些扩展点，作者在独立 UE 工程中使用游戏专属 SDK，玩家安装匹配的 `.mod` 文件。

[游戏接入入门](Docs/GettingStarted/GameDeveloper.zh-CN.md) · [制作第一个 Mod](Docs/GettingStarted/ModAuthor.zh-CN.md) · [文档首页](Docs/README.zh-CN.md) · [常见问题](Docs/FAQ.zh-CN.md)

## 适合谁用

- **游戏团队**在 UE C++ 工程中接入 `ModFramework`。同一套 C++ 和蓝图声明用于生成宿主绑定和 SDK。游戏决定从哪里发现 Mod、授予哪些权限，以及扩展何时参与玩法。
- **Mod 作者**需要游戏方发布的 SDK 和匹配的编辑器。可以继承公开的蓝图行为父类、编写编译到 WebAssembly（WASM）的 C++20 代码、提供 Cooked 内容，也可以混合使用，无需游戏私有源码。
- **玩家**按游戏的安装说明操作。游戏必须先接入 UMF，无法通过把仓库复制到任意已发行的 UE 游戏里来增加 Mod 支持。

### 框架提供哪些能力

- 调用类型化游戏 API，通过同步 Hook 扩展操作，或订阅 Event。
- 在内容槽登记资产，在获准的锚点应用 World Patch，并在 World 内共享服务。
- 在本机打包，选择版本并校验归档。按需安装同级插件 `ModExtensions_Distribution`，接入账号、下载、导入、配置方案和发布。

## 同一项操作，两个工程

示例中的游戏 Actor `AScoreBoard` 公开读分接口，并且仅开放改分操作的 Post 阶段。

~~~cpp
MOD_EXPORT_API()
int32 GetScore() const;

MOD_EXPORT_HOOK(NoPre, NoOn)
int32 ChangeScore(int32 Delta);
~~~

WASM Mod 直接继承生成的 SDK 类 `UScoreBoardModBehavior`。玩法调用 `ChangeScore` 后，以下覆写从同一个 Actor 读取更新后的分数。

~~~cpp
void Hook_PostChangeScore() override
{
    UE_LOG(LogTemp, Log, TEXT("ScoreEcho score=%d"), GetScore());
}
~~~

## 快速开始

1. **游戏侧**按[接入教程](Docs/GettingStarted/GameDeveloper.zh-CN.md)安装插件、开放计分板并构建 Editor 目标，在关卡编辑器选择 **Mod → 生成 Mod SDK**。
2. **作者侧**在空工程中[创建 ScoreEcho](Docs/GettingStarted/ModAuthor.zh-CN.md)，安装游戏 SDK，选择 **打包Mod**。C++ Mod 需要 SDK 的 WASM 头文件及编译器。蓝图需要 SDK 与游戏两端匹配的行为类型，还要为目标平台 Cook。
3. **回到游戏**，安装 `Saved/PackagedMods/` 下的成品，重新启动游戏并触发分数变化。[故障排查](Docs/Troubleshooting.zh-CN.md)

## 环境与项目状态

UMF 处于 Beta 阶段，开发基线为 UE 5.6.1。更高版本属于目标范围，需单独验收。SDK 须匹配游戏发行版及具体 Editor 构建。已发布版本请查阅 [Releases](https://github.com/Nelaric/UnrealModFramework/releases) 和对应 Git 标签。分支文档描述该分支的代码。

游戏目标包括 Windows、Linux x64，macOS x64 和 ARM64，以及 Android 和 iOS/iPadOS ARM64 真机。纯 WASM 包可以跨兼容目标使用，含 UE 资产时整包绑定到一个目标和内容后端。[兼容性与限制](Docs/Compatibility.zh-CN.md) · [迁移](Docs/Migration.zh-CN.md)

## 文档导航

| 我希望 | 从这里开始 |
| --- | --- |
| 了解 UMF | [术语表](Docs/Glossary.zh-CN.md) · [框架设计](Docs/Design.zh-CN.md) |
| 接入并发行游戏 | [游戏开发者指南](Docs/GameDeveloperGuide.zh-CN.md) · [配置](Docs/Reference/Configuration.zh-CN.md) |
| 制作或分发 Mod | [SDK 随附的 Mod 作者指南](UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md) |
| 查阅接口 | [API 参考](Docs/API/README.zh-CN.md) · [文件与工具](Docs/Reference/Tools.zh-CN.md) |
| 参与框架开发 | [框架开发指南](Docs/Development.zh-CN.md) · [贡献指南](CONTRIBUTING.zh-CN.md) |

## 安全性

宿主通过 Wasmtime/Pulley 解释执行 WASM 并限制导入。蓝图执行和 Cooked 资产加载在 UE 中进行，处于该沙箱之外。请核实包的来源，批准确切的 Cooked 归档，并限制开放的操作。[信任与权限](Docs/Security.zh-CN.md)

## 社区与许可

在 [Issues](https://github.com/Nelaric/UnrealModFramework/issues) 中查找已知问题或[提交报告](https://github.com/Nelaric/UnrealModFramework/issues/new/choose)。提交改动及审阅流程见[贡献指南](CONTRIBUTING.zh-CN.md)。

除另有说明外，项目自有材料采用 MIT 许可证。Unreal Engine 和第三方材料沿用各自的条款。 [许可证](LICENSE) · [版权与第三方声明](NOTICE.md)
