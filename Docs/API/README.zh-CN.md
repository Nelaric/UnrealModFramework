<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# UnrealModFramework API

已发布参考文档由 `main` 的公共头文件生成。游戏专属声明以游戏的发行 SDK 为准。 [已发布 API](https://docs.nelaric.com/UnrealModFramework/API/)

查阅特定版本时，先切换到该修订，将 Doxygen 1.18.0 加入 `PATH`，在仓库根目录运行 `python Scripts/run_doxygen.py`，再打开 `.tools/api-docs/html/index.html`。 [API 开发与发布](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Development.zh-CN.md#api-%E6%96%87%E6%A1%A3)

## 蓝图行为 SDK

`GameExport/Public` 下每个导出类型的头文件定义其具有 UE 反射的 `UModBehavior` 子类。`<GameSDK>ModBehaviors.h` 汇总包含这些头文件。每个已发布的 `Hook_Pre*`、`Hook_On*`、`Hook_Post*` 及 `Event_*` 回调都有无参蓝图原生事件 `ExecuteX()` 和 C++ 虚函数 `X()`，默认实现转发给 `X()`。公开 API 通过行为类的成员调用。蓝图成员节点根据调用结果进入相应的执行分支。对有返回值的 API，C++ 成员返回 `TOptional<T>`，对无返回值的 API 则用 `bool` 报告调用成败。按 API 签名读取业务结果。授权别名、提供者、服务及 API 返回值提供带类型的行为引用。`BindEvent_*()` 与 `UnbindEvent()` 使用 World 分发器。已授权的 On 覆写须调用一次 **Next Mod Hook**，成功时返回零，失败时返回宿主 continuation 错误。需要显式选择载荷和操作时，使用蓝图扩展库。 [Mod 作者指南](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#创建-mod-行为蓝图)

## Native SDK

Native SDK 的原生类型和生命周期接口位于 `UObject.h` 和 `ModInstance.h`。`ModReflection.h` 描述 Mod 自有字段和可调用方法。`ModArchive.h` 提供保存和恢复函数。生成的游戏行为头文件和 `GameNativeSDK.h` 包含公开的游戏操作及 Event 适配器。

`UMF_OpenGameInstanceV0` 通过 `UMF_GameInstanceHostV0` 和 `UMF_GameInstanceSessionV0` 创建原生 Mod 的持久化状态。World 注册使用 `UMF_ExtensionHostV0`、`UMF_ExtensionCallV0` 和 `UMF_ExtensionSessionV0`。这些记录定义于 `ModExtensionABI.h`。API 槽表及其 ABI 指纹独立生成。`UModExtensionSubsystem::ReflectNativeMod` 可访问所选 Mod 的 World 会话可见对象，响应写入调用方持有且有大小限制的缓冲区。

反射记录使用小端整数和带长度前缀的 UTF-8 字符串。对象列表响应包含一个 `uint32` 数量，随后是各对象的 `uint64` 身份和类型名。类型描述包含类型名和基类名，随后是带数量的属性和函数描述。属性描述包含名称、标志及值标签。函数描述包含名称、带数量的参数标签和结果标签。读取属性返回一个带标签的值，写入属性接收一个带标签的值。函数调用接收 `uint32` 参数数量及相应的带标签值，返回一个带标签结果。值标签按顺序表示 `void`、`bool`、`int8`、`uint8`、`int16`、`uint16`、`int32`、`uint32`、`int64`、`uint64`、`float`、`double`、UTF-8 字符串、Mod 强引用对象身份和 Mod 弱引用对象身份。保存和恢复使用与 `Serialize` 和 `Deserialize` 相同的版本化字段归档。

游戏对象操作使用已配置的 World 别名和现有生成的 API 表。游戏对象的 SDK 类型描述公开的行为类型。游戏属性及未导出的函数没有 SDK 反射条目。 [Mod 作者指南](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#编写-c20-原生-mod)
