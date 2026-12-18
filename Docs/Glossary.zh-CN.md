<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Glossary.md) | 简体中文

# 术语表

[文档首页](README.zh-CN.md) · [架构](Design.zh-CN.md) · [API 参考](API/README.zh-CN.md)

## 工程与接口

| 术语 | 在 UMF 中的含义 |
| --- | --- |
| UMF | UnrealModFramework 的简称。核心插件为 `ModFramework`。 |
| Host（宿主） | 运行时指接入框架的游戏。构建宿主指运行工具的桌面计算机。 |
| Mod SDK | 游戏专属声明、生成类型及适配具体 Editor 构建的制作工具。 |
| Contract（契约） | 游戏与 SDK 共享的公开身份、签名、作用域与允许操作。 |
| Projection（投影） | 游戏类型、值或操作在 SDK 中的表示，只公开选定的接口。 |
| API | 游戏向 Mod 开放的可调用操作。 |
| ABI | 应用二进制接口，规定分别构建的组件如何传递调用和数据。 |
| WASM | WebAssembly。SDK 将 C++20 编译为由宿主解释执行的 wasm32 程序。 |
| UBT / UHT | Unreal Build Tool 调度目标构建。Unreal Header Tool 处理反射头文件并承载导出集成。 |

## 玩法

| 术语 | 在 UMF 中的含义 |
| --- | --- |
| Capability / Grant（能力与授权） | 能力是游戏开放的操作，授权决定特定 Mod 可否使用该操作。 |
| GameInstance（游戏实例） | UE 游戏实例。其 Mod 会话跨地图保留选定包与持久实例。 |
| World（世界） | 具有独立计划、服务、对象绑定和回调的 UE 世界。 |
| Mod Behavior（Mod 行为） | 直接继承公开父类、作用于 World 的实现。成员调用可使用回调来源。 |
| Hook | 实际操作中的同步扩展点，可开放 Pre、On、Post 阶段。 |
| Continuation（续调） | On 包装者向下一个处理器或核心操作发起的一次性调用。 |
| Event（事件） | 立即或在 World Tick 投递的公开通知。 |
| Provider / Binding（提供者与绑定） | 提供者是实现 API 的有效对象，绑定允许在限定作用域使用其公开视图。 |
| 内容槽 / World Patch | 内容槽定义逻辑资产的选择规则，World Patch 在获准的 World 锚点应用效果。 |

## 包与资产

| 术语 | 在 UMF 中的含义 |
| --- | --- |
| GUID / Mod ID | 稳定的 Mod 身份，选择包时用 32 位小写十六进制表示。 |
| Cook | UE 把资产转换为特定游戏目标所需内容的过程。 |
| Pak / IoStore | UE 容器后端。Pak 使用 `.pak`。本流程中 IoStore 使用 `.utoc`、`.ucas` 及配套 Pak 数据。 |
| Mount Point（挂载点） | 让 UE 在 `/Mod_<guid>/` 这类逻辑根下解析包的映射。 |
| `.mod` | UMF 归档，包含元数据以及 WASM 程序、Cooked 容器或两者。 |
