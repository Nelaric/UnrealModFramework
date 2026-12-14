<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文 <img src="Docs/Assets/Logo.png" alt="UnrealModFramework 标志" align="right" width="26%">

# UnrealModFramework

[![版本](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fapi.github.com%2Frepos%2FNelaric%2FUnrealModFramework%2Fproperties%2Fvalues&query=%24%5B0%5D.value&label=version&color=blue)](https://github.com/Nelaric/UnrealModFramework/custom-properties)
[![UE 5.6.1+](https://img.shields.io/badge/UE-5.6.1%2B-313131?logo=unrealengine&logoColor=white)](#环境与项目状态)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![PRs welcome](https://img.shields.io/badge/PRs-welcome-brightgreen.svg)](CONTRIBUTING.zh-CN.md)
[![发行版本](https://img.shields.io/github/v/release/Nelaric/UnrealModFramework?include_prereleases&display_name=tag)](https://github.com/Nelaric/UnrealModFramework/releases)

UnrealModFramework 为 Unreal Engine 游戏提供显式 Mod 支持。游戏开发者决定开放哪些 C++ 和蓝图能力。Mod 作者在独立 UE 工程中使用游戏专属 SDK。游戏加载与发行版本兼容的 `.mod` 包。

- 从 C++ 和蓝图导出类型化 API、同步 Hook 和 Event。
- 加载 Cooked 内容并应用 World 作用域扩展，包括内容注册、World Patch 和共享服务。
- 构建游戏 SDK，让作者把 C++ 编译为通用 WASM，含 UE 资产的 Mod 每个目标单独打包。
- 从游戏导出的 UE 父类创建 Mod 行为蓝图，覆写公开的 Hook 和 Event。
- 使用生成的行为类、生命周期覆盖和 Mod 自有对象反射编写独立 C++20 Mod。

## 环境与项目状态

UnrealModFramework 面向 UE 5.6.1 及更高版本。开发和 CI 使用 UE 5.6.1。使用与游戏发行版本及实际 Editor 构建匹配的作者 SDK。目标包括 Windows 和 Linux 的 x86_64、Android 和 iOS / iPadOS 的 ARM64，以及 macOS 的 x86_64 与 ARM64。具体游戏已验证的平台、配置和内容后端由发行方说明。ModFramework 处于预发行开发阶段。

游戏只需安装 **ModFramework** 即可开发、构建和加载 Mod。需要平台账号、下载、导入、管理或在线发布时，再安装同级插件 **ModExtensions_Distribution**。

> [!WARNING]
> 当前 `main` 分支的代码已可用于游戏端集成与测试，但在隔离加载机制就绪前（预计在 **`v1.0.0` or `v1.0.0-rc.0`** 前实现），**不建议在公开发布或已上线的项目中使用当前的非隔离动态库加载方式。**

## 指南

| 读者 | 指南 |
| --- | --- |
| 游戏开发者或发行方 | 安装插件、接入玩法并发布带本机打包工具的游戏 SDK。 [游戏开发者指南](Docs/GameDeveloperGuide.zh-CN.md) |
| Mod 作者 | 安装游戏 SDK、制作 Mod、打包并验证。 [Mod 作者指南](UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md) |
| 框架贡献者或维护者 | 构建工具和 TestSuite、执行检查、遵循编码规范并发布 API 文档。 [框架开发指南](Docs/Development.zh-CN.md) |
| 查阅框架行为的读者 | 了解组件职责及运行时、多人、存档和信任契约。 [框架设计](Docs/Design.zh-CN.md) · [API 参考](Docs/API/README.zh-CN.md) |

分支、提交和审阅要求见[贡献指南](CONTRIBUTING.zh-CN.md)。

除另有说明外，项目自有材料采用 MIT 许可证。Unreal Engine 和第三方材料沿用各自的条款。 [许可证](LICENSE) · [版权与第三方声明](NOTICE.md)
