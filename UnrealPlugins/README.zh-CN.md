<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# Unreal Engine 插件

游戏工程先接入 `ModFramework`。只需加载本地 `.mod` 文件时，核心插件就够了。各扩展插件都依赖核心插件，可以按需组合启用。

| 插件 | 主要作用 | 适用场景 |
| --- | --- | --- |
| [ModFramework](ModFramework/) | 开放游戏 API、Hook 和事件，生成作者 SDK，提供 Mod 打包和加载能力。支持 WebAssembly、蓝图行为和 Cooked 资产。 | 为游戏[首次接入 Mod 支持](../Docs/GettingStarted/GameDeveloper.zh-CN.md)。 |
| [ModExtensions_Convenience](ModExtensions_Convenience/README.zh-CN.md) | 提供游戏侧 C++ 接口，支持资源绑定、场景锚点、数据扩展、服务、对象访问、存档和联机检查。 | 一行代码选择角色模型，或给运行中生成的车辆开放挂载点。 |
| [ModExtensions_Distribution](ModExtensions_Distribution/README.zh-CN.md) | 导入本地文件，搜索在线目录，管理安装、版本和配置方案，并提供编辑器发布工具。 | 让玩家在游戏内管理 Mod，或接入分发平台。 |
| [ModExtensions_Lua](ModExtensions_Lua/README.zh-CN.md) | 在沙箱中执行 Lua 源码，并在作者 SDK 中提供 Lua 接口声明。 | 让作者用 Lua 脚本调用游戏开放的接口，扩展玩法。 |

将选用的插件并排安装到 `<游戏>/Plugins/` 下，在游戏工程中启用。发行包安装和源码接入步骤见[游戏开发者指南](../Docs/GameDeveloperGuide.zh-CN.md#安装-modframework)。

**Mod 作者**请从[安装游戏 SDK](../Docs/GettingStarted/ModAuthor.zh-CN.md)开始。**玩家**请参阅[社区 Mod 安装指南](../Docs/GettingStarted/Player.zh-CN.md)。
