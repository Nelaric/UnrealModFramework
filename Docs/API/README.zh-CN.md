<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# UnrealModFramework API

[在线参考](https://docs.nelaric.com/UnrealModFramework/API/)描述 `main` 上的框架头文件。具体发行版提供的类、权限和回调以游戏方 SDK 为准。指向生成站点以外文档的链接打开仓库 `main` 页面，旧版安装请切换到匹配标签。

[文档首页](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/README.zh-CN.md) · [游戏接入](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/GameDeveloperGuide.zh-CN.md) · [作者 SDK](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md) · [配置](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Reference/Configuration.zh-CN.md) · [工具](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Reference/Tools.zh-CN.md) · [故障排查](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Troubleshooting.zh-CN.md)

## 游戏接入

可在参考站点按类名或头文件名搜索。除非接口另有说明，运行时操作在游戏线程执行。

| 任务 | 公开入口 | 调用约定 |
| --- | --- | --- |
| 导出能力 | `ExportMetadata`、`ModExportMacros.h` | 使用 `MOD_EXPORT_API`、`MOD_EXPORT_HOOK` 或 `MOD_EXPORT_EVENT` 标记方法。图表导出使用蓝图编辑器的**蓝图Mod导出**面板。 |
| 检查下载 | `ModArchiveInspection.h` 中的 `Mod::Loader::InspectArchive` | 运行时配置初始化后读取稳定的物理文件，允许工作线程调用。检查元数据和摘要，不执行准入或挂载。 |
| 包准入 | `ModLoader.h` 中的 `Mod::Loader::IModLoaderModule::Get()` | `LoadPackage` 接收路径、字节或可定位归档。成组加载用 `LoadPackageSet` 或 `LoadDirectory`，查看 `FLoadResult::Error` 及 `Detail`。 |
| 提供游戏访问 | `ModEnv` 的 `UModAPIHostSubsystem` | 注册有效提供者，保留注册对象，在对应 World 或本地玩家上下文打开调用方。`ModAPI` 检查作用域和权限。 |
| 管理 World | `ModEnv` 的 `UModExtensionSubsystem` | 在 `Prepare` 前定义槽位与锚点。检查返回值和 `IsReady`，失败时用 `GetFailure` 或 `SetFailureHandler`，结束会话前调用 `Stop`。 |
| 存档或联机 | `Mod::Extension::FModExtensionSave` 和 `FModNetworkHandshake` | 游戏提供迁移、接入待处理连接并决定何时开放玩法。 |

显式选择包时先关闭自动准备。包已准入、`Host` 与 `WorldExtensions` 有效且策略匹配时，可采用以下流程。两处失败都要处理诊断并安排清理。

~~~cpp
FString Error;
if (!Host.StartExtensionSession(Selection, Grants, Error))
{
    return false;
}
if (!WorldExtensions.Prepare(MoveTemp(Policy), Error))
{
    WorldExtensions.Stop();
    return false;
}
return WorldExtensions.IsReady();
~~~

## 生成的 SDK 接口

以导出的 `AScoreBoard` Actor 为例，作者包含 `ScoreBoard.h`，扩展类直接继承 `UScoreBoardModBehavior`。两个相互独立的类型系统使用相同名称。SDK 仅生成游戏发布的操作。

| 接口 | 在 `Hook_PostChangeScore` 中调用 `GetScore` |
| --- | --- |
| 蓝图 | 覆写公开回调，在 **Self** 上调用继承的成员，先看执行分支再读取值。**Failed** 表示调用失败。 |
| `GameExport` 的 UE 反射 C++ | `GetScore()` 返回 `TOptional<int32>`。无返回值操作用 `bool` 表示调用成败，业务值与调用是否成功相互独立。 |
| WASM C++20 | `GetScore()` 直接返回 `int32`，无返回值操作返回 `void`。绑定失效或调用被拒绝时可能触发陷阱。宿主控制活动源对象并逐次校验。 |

### 蓝图行为 SDK

`Source/GameExport/Public/` 包含反射的 `UModBehavior` 子类，`<插件名>ModBehaviors.h` 汇总行为头文件。生成的蓝图原生事件 `ExecuteX()` 默认转发到虚函数 `X()`。自动 Hook 和 Event 覆写无参数。处理载荷时，通过 **Register Mod Extension** 传入已声明的契约及兼容函数。零表示成功，−1 可能表示所有者、线程或桥接无效。保留返回的订阅令牌。

借用视图在回调返回时失效。独立绑定可通过获准的类型化 Find 节点、提供者、服务或 API 返回值取得。使用 `BindEvent_*` 和 `UnbindEvent` 管理订阅。On 包装者须调用一次且仅一次 **Next Mod Hook**，错误发生时不能重放下游已提交的操作。

### WASM SDK

在 `Native/Include/SDK/Public/` 中使用公开行为头文件、生命周期头 `ModInstance.h`、Mod 自有成员反射头 `ModReflection.h` 和字段归档头 `ModArchive.h`。`GameNativeSDK.h` 包含生成的操作及别名，`ModWasmTypes.json` 列出可识别的父类和回调。SDK 路径和命名空间仍使用 `Native`，构建产物为 `Code/Main.wasm`。

On 包装者调用一次 `Next()`，Event 覆写采用 `Event_<成员名>()`。仅反射 Mod 自有对象。游戏提供类型化操作和不透明绑定。[完整示例](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#wasm)

## 生命周期与失败

1. `OnModLoadCompleted` 初始化会话状态。仅收到挂载通知无法确定 World 已就绪。
2. `OnModRegister` 注册订阅和服务，`OnModBind` 绑定消费者。只有 WASM 生命周期实现可声明 `OnModWorldReady`。每个 World 为每个具体行为类单独创建实例。
3. 在 `OnModWorldClosing` 释放 World 引用。GameInstance 跨地图保留。最终释放前调用 `OnModBeforeUnload`。全部 World 排空后结束会话。

使用 `TModResult` 时先检查 `IsSuccess()`，有返回值时再调用 `GetValue()`。`GetError()` 返回 `Mod::API::EError`。绑定过期应重新获取，`PermissionDenied` 或 `ReadOnly` 需核对宿主策略，签名不匹配需重新生成。包准入使用另一套枚举 `Mod::Loader::ELoadError`。

## 框架内部与迁移

执行器工厂、生成的桥接、槽表、`ModWasmABI.h` 和传输记录属于框架内部。开发时使用 SDK 生成的方法。旧原生库入口和宿主反射流程仅用于历史迁移。[迁移](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Migration.zh-CN.md) · [架构](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Design.zh-CN.md) · [安全](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Security.zh-CN.md)

如需其他修订的参考，请切换到该修订，将 Doxygen 1.18.0 加入 `PATH`，在仓库根目录运行 `python Scripts/run_doxygen.py`，然后打开 `.tools/api-docs/html/index.html`。[API 文档与发布](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Development.zh-CN.md#api-%E6%96%87%E6%A1%A3)
