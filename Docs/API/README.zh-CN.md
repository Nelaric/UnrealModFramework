<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# UnrealModFramework API

[在线参考](https://docs.nelaric.com/UnrealModFramework/API/)由 `main` 分支的框架头文件生成；某款游戏具体公开了哪些类、权限和回调，以游戏方提供的 SDK 为准。从生成站点跳出到仓库的链接默认指向 `main`，使用旧版时请切到对应 Git 标签。

[文档首页](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/README.zh-CN.md) · [游戏接入](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/GameDeveloperGuide.zh-CN.md) · [作者 SDK](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md) · [配置](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Reference/Configuration.zh-CN.md) · [工具](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Reference/Tools.zh-CN.md) · [故障排查](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Troubleshooting.zh-CN.md)

## 游戏接入

在线参考支持直接搜类名或头文件名。除非接口特别注明，运行时调用都在 Game Thread 上执行。

| 任务 | 公开入口 | 调用约定 |
| --- | --- | --- |
| 导出能力 | `ExportMetadata`、`ModExportMacros.h` | C++ 用 `MOD_EXPORT_API`、`MOD_EXPORT_HOOK` 或 `MOD_EXPORT_EVENT` 标记；蓝图在**蓝图Mod导出**面板配置。 |
| 检查下载 | `ModArchiveInspection.h` 中的 `Mod::Loader::InspectArchive` | 运行时配置初始化完成后可读取稳定的本地文件（支持工作线程），只验元数据和摘要，不做准入或挂载。 |
| 包准入 | `ModLoader.h` 中的 `Mod::Loader::IModLoaderModule::Get()` | `LoadPackage` 支持路径、字节切片或可定位归档；成组加载用 `LoadPackageSet` 或 `LoadDirectory`，看 `FLoadResult::Error` 和 `Detail`。 |
| 提供游戏访问 | `ModEnv` 的 `UModAPIHostSubsystem` | 注册存活提供者并留住注册句柄，在对应的 World 或本地玩家上下文打开调用方，`ModAPI` 负责作用域与权限检查。 |
| 准备核心 World 计划 | `ModEnv` 的 `UModExtensionSubsystem` | 在 `Prepare` 前定义核心内容槽与必需的 Patch 锚点。检查返回值和 `IsReady`，失败时查看 `GetFailure` 或使用 `SetFailureHandler`，结束会话前调用 `Stop`。 |
| 在运行中绑定资产和组件 | [可选运行时插件中的 `ModConvenience.h`](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md) | 游戏 C++ 用 `Mod::ContentSlot` 查询一次，或在 World 就绪前后用 `Mod::BindContentSlot` 绑定成员。`Mod::SpawnAnchor` 和 `Mod::AttachAnchor` 接受存活的场景组件。 |
| 访问服务、对象和存档数据 | [`ModConvenience` 指南](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md#服务与对象) | 每次调用前检查游戏侧 `Mod::GetService<T>` 句柄。`Mod::FindObject<T>` 按 World 别名借用对象。`Mod::BindSaveData` 跟随当前存档槽位。 |
| 存档或联机 | `Mod::Extension::FModExtensionSave` 和 `FModNetworkHandshake` | 由游戏提供存档迁移、接入待处理连接握手并决定何时放行玩法。 |

手动选择包时先关闭自动准备。在包已准入、`Host` 和 `WorldExtensions` 有效且策略配套的前提下，调用顺序如下（两步报错都要处理，失败后记得清理）：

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

以导出的 `AScoreBoard` Actor 为例：作者包含 `ScoreBoard.h`，直接继承 `UScoreBoardModBehavior`。两套独立的类型系统共用同一个类名，SDK 只会生成游戏实际公开的操作。

| 接口 | 在 `Hook_PostChangeScore` 中调用 `GetScore` |
| --- | --- |
| 蓝图 | 覆写公开回调，在 **Self** 上调继承的节点，先看执行分支再读返回值（**Failed** 表示调用失败）。 |
| `GameExport` 的 UE 反射 C++ | `GetScore()` 返回 `TOptional<int32>`，无返回值操作返回 `bool`，把调用成败和业务值分开。 |
| WASM C++20 | `GetScore()` 直接返回 `int32`，无返回值操作返回 `void`；绑定失效或被拒时可能触发陷阱，宿主跟踪当前源对象并逐次校验。 |
| Lua（可选） | 在 `ScoreBoard:Hook_PostChangeScore` 里用 `self:GetScore()` 或 `GetScore()` 读取当前源对象。实际名称以 `Generated/Game.lua` 为准。 |

### 蓝图行为 SDK

`Source/GameExport/Public/` 下存放带反射的 `UModBehavior` 子类，由 `<插件名>ModBehaviors.h` 统一汇总。生成的 `BlueprintNativeEvent` `ExecuteX()` 默认转发给虚函数 `X()`。自动 Hook 和 Event 覆写本身不带参数；需要拿载荷时，调用 **Register Mod Extension** 传入已声明的契约和匹配函数（返回 0 表示成功，−1 通常是所有者、线程或桥接无效，记得保存订阅令牌）。

回调里借来的对象视图一返回就会失效；想拿独立绑定，请用获准的类型化 Find 节点、提供者、服务或 API 返回值。事件监听用 `BindEvent_*` 和 `UnbindEvent` 管理。`On` 包装者必须调用 **Next Mod Hook** 恰好一次，下游已经提交过的操作绝不能在出错时重放。

### WASM SDK

`Native/Include/SDK/Public/` 下有公开行为头文件，以及生命周期头 `ModInstance.h`、Mod 自有成员反射头 `ModReflection.h` 和字段归档头 `ModArchive.h`。`GameNativeSDK.h` 汇总生成的操作与别名，`ModWasmTypes.json` 列出可识别的父类和回调。SDK 路径保留了 `Native` 命名。`Wasm` 执行器按归档索引读取 `Main.wasm` 和描述文件 `Program.json`。

WASM 侧的 `On` 包装者调用 `Next()` 恰好一次，Event 覆写写作 `Event_<成员名>()`。只对 Mod 自己的对象做反射，访问游戏统一走公开的类型化接口和不透明绑定。见[完整示例](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#wasm)。

### Lua SDK

作者 SDK 在 `Resources/Authoring/<key>/Generated/Game.lua` 中提供 LuaLS 声明。在 `Scripts/Lua/` 下使用公开别名编写脚本，游戏操作要在有效回调内执行。包装回调应调用一次 `Mod.Next(...)`。详见 [Lua 回调、对象引用与服务](https://github.com/Nelaric/UnrealModFramework/blob/main/UnrealPlugins/ModExtensions_Lua/README.zh-CN.md)。

## 生命周期与失败

1. `OnModLoadCompleted` 用来初始化会话级状态；只收到挂载通知并不代表 World 已经就绪。
2. `OnModRegister` 注册订阅与服务，`OnModBind` 绑定消费方。宿主发布计划后调用已声明的 `OnModWorldReady` 回调。每个 World 都会为每个具体行为类创建独立实例。
3. 在 `OnModWorldClosing` 里释放 World 引用。GameInstance 会跨地图存活，最终释放前会调 `OnModBeforeUnload`，等所有 World 都排空后再结束会话。

处理 `TModResult` 时先判 `IsSuccess()` 再取 `GetValue()`，`GetError()` 返回 `Mod::API::EError`。绑定过期就重拿，遇到 `PermissionDenied` 或 `ReadOnly` 查宿主策略，签名不匹配就重生成。包准入错误另用枚举 `Mod::Loader::ELoadError`。

## 框架内部与迁移

执行器工厂、生成的桥接层、槽表、`ModWasmABI.h` 和传输记录都属于框架内部实现，开发时直接用 SDK 生成的方法即可。旧原生库入口和宿主反射流程仅供历史迁移参考。[迁移](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Migration.zh-CN.md) · [架构](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Design.zh-CN.md) · [安全](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Security.zh-CN.md)

想看其他版本的参考文档，切到对应提交或标签，把 Doxygen 1.18.0 加进 `PATH`，在仓库根目录执行 `python Scripts/run_doxygen.py`，再打开 `.tools/api-docs/html/index.html`。[API 文档与发布](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Development.zh-CN.md#api-%E6%96%87%E6%A1%A3)
