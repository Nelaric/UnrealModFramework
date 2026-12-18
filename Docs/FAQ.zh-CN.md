<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](FAQ.md) | 简体中文

# 常见问题

[文档首页](README.zh-CN.md) · [游戏接入入门](GettingStarted/GameDeveloper.zh-CN.md) · [第一个 Mod](GettingStarted/ModAuthor.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

## 评估 UMF

### 能为任意已发行的 UE 游戏制作 Mod 吗？

不能。游戏需要接入宿主绑定、提供扩展点并制定加载策略。请向游戏方确认哪些版本支持 Mod 以及如何获取 SDK。玩家只需要游戏和获准的包。

### UMF 与 UE 插件有什么关系？

游戏在构建时接入 UE 插件。UMF 根据指定声明生成游戏 SDK，提供制作工具，并在运行时执行包准入。Mod 作者分发 `.mod` 归档，玩家的安装方式由游戏决定。

### 可以只用蓝图吗？

Mod 作者可使用蓝图工程、匹配的预构建 SDK、已发布父类和平台 Cook 支持。游戏团队需要 C++ 宿主构建及匹配的运行时类型，接入后设计师可通过图表发布 API、Hook 和 Event。

### 支持哪些平台？

按构建机选框架压缩包，按编辑器选作者 SDK，按玩家的游戏目标选内容包。这三者可能不同。参阅[矩阵与限制](Compatibility.zh-CN.md)并核对游戏方验收的组合。

## 制作 Mod

### 需要游戏源码、Visual Studio 或单独的 WASI SDK 吗？

教程只需要游戏公开 SDK，随附的 WASM 编译器在作者本机编译客体代码。额外的 UE 构建和目标 Cook 可能需要平台工具。组装 SDK 的发行方负责提供或准备合适的编译器。

### 应该选 API、Hook 还是 Event？

读取分数这类公开操作通过 API 请求。需要参与改分方法的执行时使用 Hook。游戏显式通知已发生的事实时订阅 Event。只能使用已开放阶段和获准操作。[API 指南](API/README.zh-CN.md)

### 为什么 SDK 中仍有 UObject 或 Native 这样的名称？

在 WASM 中，这些是 SDK 类型、文件路径和命名空间，提供熟悉的 C++ 写法。无法直接解引用引擎指针、加载系统库或任意调用 UE 方法。请用公开方法和获准的别名。[迁移](Migration.zh-CN.md)

### 必须编写 Extensions.json 吗？

生成的覆写自动提供回调契约。手动订阅、依赖、服务、内容槽、Patch、互斥或权限要求需要额外声明。[声明示例](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#声明并绑定扩展)

### 一个包能同时包含 C++ 和蓝图吗？

可以。每个具体扩展直接继承公开 SDK 父类，多个实现可共用父类。增加一个蓝图就会使整个归档绑定到具体目标，并受 Cooked 内容审批约束。

### 用同名文件可以覆盖游戏资产吗？

不能。作者资产从 `/Game/` 迁移到 GUID 包根，需通过游戏定义的内容槽、Patch 或显式游戏操作使用。[资产路径](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#资产与身份)

## 运行与分享

### 版本一致，为什么包仍被拒绝？

游戏还会检查身份、契约、依赖、目标、摘要和权限。`Untrusted` 可能说明摘要未获批准或缺少授权。[信任策略](Security.zh-CN.md) · [加载诊断](Troubleshooting.zh-CN.md#加载)

### 监听目录就能热重载吗？

活动会话固定包集合。变更可能需要新会话才生效，已挂载修订发生冲突时可能需要新进程。验证替换版本时请重启游戏。

### 多人游戏和存档会自动兼容吗？

游戏方须接入握手、确保双方使用获准的一致玩法计划并迁移存档。更改启用集合前请核对游戏的兼容性策略。[游戏接入](GameDeveloperGuide.zh-CN.md#存档与多人游戏)
