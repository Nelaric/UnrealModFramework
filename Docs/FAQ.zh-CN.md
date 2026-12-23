<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](FAQ.md) | 简体中文

# 常见问题

[文档首页](README.zh-CN.md) · [游戏接入入门](GettingStarted/GameDeveloper.zh-CN.md) · [第一个 Mod](GettingStarted/ModAuthor.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

## 评估 UMF

### 能为任意已发行的 UE 游戏制作 Mod 吗？

不行。游戏本身必须接入宿主绑定、开放扩展点并定义加载策略。你可以向游戏方确认哪些版本支持 Mod 以及在哪下载 SDK。对玩家来说，只要有游戏本体和[兼容的 `.mod` 包](GettingStarted/Player.zh-CN.md)就行。

### UMF 与 UE 插件有什么关系？

游戏团队在构建期把 UMF 作为 UE 插件装进工程。之后 UMF 会根据选定的声明生成游戏 SDK、提供制作工具，并在运行时校验和加载包。Mod 作者发布的是 `.mod` 归档，玩家具体怎么安装由各款游戏自己决定。

### 可以只用蓝图吗？

Mod 作者可以——前提是工程使用匹配的预构建 SDK、游戏公开了蓝图行为父类，并且具备对应目标平台的 Cook 支持。游戏侧仍需要 C++ 宿主构建以及对应的运行时类型；接入完成后，策划就能直接在蓝图里发布 API、Hook 和 Event。

### 支持哪些平台？

需要区分三个维度：按构建机选框架压缩包，按编辑器环境选作者 SDK，按玩家的游戏平台选内容包，这三者不必相同。具体请查[兼容性矩阵与限制](Compatibility.zh-CN.md)，并以游戏方实际验收过的组合为准。

## 制作 Mod

### 可以直接安装 Lua 源文件吗？

玩家安装作者打包的 `.mod` 文件。作者使用[支持 Lua 的游戏 SDK](../UnrealPlugins/ModExtensions_Lua/README.zh-CN.md)，把 UTF-8 源文件放在作者工程的 `Scripts/Lua/` 下。游戏本身必须包含 Lua 执行器，单独在电脑上安装 Lua 无法给游戏添加支持。

### 需要游戏源码、Visual Studio 或单独的 WASI SDK 吗？

跑通入门教程只需要游戏方公开的 SDK，里面自带 WASM 编译器，可以直接在本地编译 Mod 代码。但如果涉及额外的 UE 构建或跨平台 Cook，可能还是需要对应的平台工具链。SDK 里的编译器由组装 SDK 的游戏发行方负责提供或配置好。

### 应该选 API、Hook 还是 Event？

想主动让游戏执行某个公开操作（比如读取分数），用 **API**；想介入某个方法的执行过程（比如改写计分逻辑），用 **Hook**；想监听游戏主动发出的通知，订阅 **Event**。无论哪种，都只能使用游戏已开放的阶段和已授权的操作。详见[API 指南](API/README.zh-CN.md)。

### 为什么 SDK 中仍有 UObject 或 Native 这样的名称？

在 WASM 里，这些只是 SDK 保留下来的类型、头文件路径和命名空间，方便 C++ 作者沿用熟悉的 UE 写法。你不能直接解引用引擎指针、加载系统动态库或随意调用 UE 方法，只能使用公开接口和允许的别名。详见[迁移指南](Migration.zh-CN.md)。

### 必须编写 Extensions.json 吗？

自动覆写会带上回调契约。Lua 打包器还能收集使用字面量的 `Mod.Subscribe` 声明和从 `Services/` 导入的服务。需要额外声明依赖、手动注册、内容槽、Patch、冲突或必需权限时，再使用 `Extensions.json`。见[声明示例](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#声明并绑定扩展)。

### 一个包能同时包含 C++ 和蓝图吗？

可以。每个具体扩展都需要直接继承公开的 SDK 父类，多个实现可以共用同一个父类。不过要注意：包里哪怕只加了一个蓝图，整个归档就会绑定到具体目标平台。

### 用同名文件可以覆盖游戏资产吗？

不行。作者的资产在打包时会从 `/Game/` 迁移到基于 GUID 的独立包根路径下，不会覆盖游戏原文件。要替换或扩展资源，请使用游戏定义的内容槽、World Patch 或专门开放的游戏接口。详见[资产路径](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#资产与身份)。

### World 启动后还能使用新的内容槽吗？

启用 [ModExtensions_Convenience](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md) 后，游戏可以在 `Prepare` 完成后给新生成的对象绑定资产。作者按游戏公布的[目录与权限约定](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md#mod-作者的资源约定)制作资源，并让打包器从入包资产的运行时引用找到替换资源。对于核心 `content` 条目，游戏仍需在 `Prepare` 前定义对应的槽。


## 运行与分享

### 版本一致，为什么包仍被拒绝？

游戏还会核对身份、契约、依赖、目标平台、载荷完整性和权限。`Untrusted` 表示缺少必需权限，`FLoadResult::Detail` 会指出缺少哪一项。排查见[权限说明](Security.zh-CN.md)和[加载诊断](Troubleshooting.zh-CN.md#加载)。

### 监听目录就能热重载吗？

不行。正在运行的会话会锁定当前启用的一组包，文件变动往往要等到新会话才生效；如果新文件跟已挂载的版本冲突，还可能需要重启整个进程。测试替换包时，建议直接重启游戏。

### 多人游戏和存档会自动兼容吗？

不会。游戏方需要接入联机握手、保证联机双方使用同一份获准的玩法计划，并处理存档数据迁移。在旧存档上增减 Mod 前，请先看对应游戏的兼容性说明。详见[游戏接入](GameDeveloperGuide.zh-CN.md#存档与多人游戏)。
