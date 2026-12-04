<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# UnrealModFramework

UnrealModFramework 为 Unreal Engine 游戏提供显式 Mod 支持。游戏开发者决定开放哪些 C++ 和蓝图能力。Mod 作者在独立 UE 工程中使用游戏专属 SDK，游戏加载与发行版本匹配的签名 `.mod` 包。

- 从游戏代码和蓝图导出类型化 API、同步 Hook 和 Event。
- 加载 Cooked 内容，应用 World 作用域的扩展，包括逻辑内容、World Patch 和跨 Mod 服务。
- 构建制作 SDK，通过游戏方的打包服务提交内容或经授权的原生扩展。

## 环境与项目状态

项目面向 UE 5.6.1 及更高版本。开发和 CI 使用 UE 5.6.1。请使用与游戏发行版本及实际 Editor 构建匹配的制作套件。桌面发行目标覆盖 Windows、Linux 和 macOS 的 x64 与 ARM64。具体游戏已验证的平台、构建配置和内容后端以发行方为准。 [发行目标与要求](Docs/ModPackaging.zh-CN.md)

ModRuntime 处于预发行开发阶段。当前版本见插件描述文件。 [插件描述文件](ModRuntime/ModRuntime.uplugin)

## 使用入口

| 目标 | 指南 |
| --- | --- |
| 启用 ModRuntime、开放扩展并构建游戏 SDK | [游戏接入](Docs/GameIntegration.zh-CN.md) |
| 安装游戏 SDK、制作 Mod 并在游戏中验证 | [Mod 作者指南](ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md) |
| 发行游戏并运营 Mod 构建服务 | [Mod 打包](Docs/ModPackaging.zh-CN.md) |
| 了解组件职责和运行时保证 | [架构](Docs/Architecture.zh-CN.md) · [公共契约](Docs/Contracts.zh-CN.md) · [API 参考](Docs/API/README.zh-CN.md) |
| 使用框架工具或开发本仓库 | [工具](Docs/Tools.zh-CN.md) · [开发流程](Docs/DevelopmentWorkflow.zh-CN.md) |

提交变更前请阅读[贡献指南](CONTRIBUTING.zh-CN.md)和[编码规范](Docs/CodingStandards.zh-CN.md)。

除另有说明外，项目自有材料采用 MIT 许可证。Unreal Engine 和第三方材料沿用各自的条款。 [许可证](LICENSE) · [版权与第三方声明](NOTICE.md)
