<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Glossary.md) | 简体中文

# 术语表

[文档首页](README.zh-CN.md) · [架构](Design.zh-CN.md) · [API 参考](API/README.zh-CN.md)

## 工程与接口

| 术语 | 在 UMF 中的含义 |
| --- | --- |
| UMF | UnrealModFramework 的简称，核心插件名为 `ModFramework`。 |
| Host（宿主） | 运行时指接入 UMF 的游戏本体；构建语境下指运行工具的桌面机器。 |
| Mod SDK | 针对某款游戏和具体 Editor 构建生成的声明、类型以及 Mod 制作工具。 |
| Contract（契约） | 游戏与 SDK 双方共用的公开身份、签名、作用域和允许操作约定。 |
| Projection（投影） | 游戏里的类型、值或操作在 SDK 侧的对应封装，只露出选定接口。 |
| API | 游戏向 Mod 开放的可调用操作。 |
| ABI | 应用二进制接口，约定独立编译的组件之间如何传递调用与数据。 |
| WASM | WebAssembly。SDK 会把 C++20 编译成 wasm32 程序，由宿主解释执行。 |
| Lua | 可选的脚本语言。游戏通过 `ModExtensions_Lua` 运行 Mod 包中的 Lua 源文件。 |
| UBT / UHT | Unreal Build Tool 负责调度目标构建；Unreal Header Tool 处理反射头文件并运行导出集成。 |

## 玩法

| 术语 | 在 UMF 中的含义 |
| --- | --- |
| Capability / Grant（能力与授权） | 能力是游戏开放出来的操作，授权则决定某个 Mod 能否调用它。 |
| GameInstance（游戏实例） | UE 的游戏实例。它的 Mod 会话会在切换地图时保留选中的包和持久实例。 |
| World（世界） | 拥有独立运行计划、服务、对象绑定和回调的 UE 世界。 |
| Mod Behavior（Mod 行为） | 直接继承公开父类、按 World 生效的实现类；在成员调用中可直接操作触发回调的对象。 |
| Hook | 嵌入在游戏实际操作里的同步扩展点，按需开放 Pre、On、Post 阶段。 |
| Continuation（续调） | On 包装处理器用来调用下一个处理器或核心操作的一次性句柄。 |
| Event（事件） | 游戏发出的公开通知，可立即投递或在 World Tick 时投递。 |
| Provider / Binding（提供者与绑定） | 提供者是实现某套 API 的存活对象；绑定则是限定作用域的访问句柄，用于使用其公开视图。 |
| 内容槽 / World Patch | 内容槽由游戏定义逻辑资产的替换规则；World Patch 在获准的 World 锚点上施加效果。 |
| [ModExtensions_Convenience](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md) | 游戏侧可选插件。其 `ModConvenience` 模块支持一次性查询资源，也能在 World 运行期间为对象成员建立持续绑定。 |

## 包与资产

| 术语 | 在 UMF 中的含义 |
| --- | --- |
| GUID / Mod ID | Mod 的固定标识，选包时用 32 位小写十六进制字符串表示。 |
| Cook | UE 把资产转换成特定游戏目标格式的过程。 |
| Pak / IoStore | UE 的资源容器格式。Pak 用 `.pak` 文件；这套流程下的 IoStore 会同时用到 `.utoc`、`.ucas` 和配套的 Pak 数据。 |
| Mount Point（挂载点） | 让 UE 在 `/Mod_<guid>/` 这类逻辑根路径下解析资产包的路径映射。 |
| `.mod` | 玩家安装的归档，包含 Mod 清单以及程序文件、Cooked 内容或两者。 |
| `.modservice` | 作者之间共享的服务声明。消费方从 `Services/` 导入声明，运行时需要提供服务的 Mod。 |
