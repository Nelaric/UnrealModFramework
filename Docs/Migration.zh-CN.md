<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Migration.md) | 简体中文

# 迁移游戏接入与 Mod

[文档首页](README.zh-CN.md) · [兼容性](Compatibility.zh-CN.md) · [配置](Reference/Configuration.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

只执行与旧工程布局对应的步骤。先查阅安装版本对应 Git 标签的文档，完整保留可用游戏、SDK、Mod 源码、GUID 和存档。以下历史名称用于识别迁移情形，不对应推定的版本时间线。

## 游戏工程

| 旧接入方式 | 当前操作 |
| --- | --- |
| `ModRuntime` 插件 | 将描述文件中的插件引用改为 `ModFramework`。旧副本移出插件搜索路径，安装一套匹配工具。 |
| 独立 `ModDistributionSteam`、`ModDistributionModio` 或 `ModDistributionNexus` 插件 | 按需启用同级 `ModExtensions_Distribution`，保留相应模块依赖。停用扩展前先检查本地放置和启动发现策略。 |
| `DefaultGame.ini` 内的 Mod 配置 | 将 `[ModLoader]`、`[ModExportMetadata]`、`[ModDistribution]`、平台实例节和 `[ModManagement]` 移到 `Config/DefaultGameMod.ini`。保留数组操作符。UE 工程身份及打包设置继续放在 `DefaultGame.ini`。 |
| `Config/ModSDK.json` 或旧 Cook 列表 | `[ModSDK]` 只使用 `PluginName`、`SDKVersion` 和 `NativeNamespace`。省略 `ModCookTargets`，作者打包时逐个选择目标。 |
| 旧宿主子系统模块路径 | `UModAPIHostSubsystem` 和 `UModExtensionSubsystem` 由 `ModEnv` 提供。按需将序列化引用更新为 `/Script/ModEnv.ModAPIHostSubsystem` 和 `/Script/ModEnv.ModExtensionSubsystem`。 |
| 独立旧工具入口 | 使用 [ModTool 命令组](Reference/Tools.zh-CN.md)，同步重新生成目标输入与 SDK 产物。中间目录仍可能沿用旧名称。 |

API 与 Hook 方法改名时，只对签名及语义等价的旧名使用 `CompatibleNames`。破坏性变更应引入新契约身份或提供兼容适配。重建 Editor 和 Game，发布 SDK 并通知作者权限及发行范围的变化。

## 从原生库迁移到 WASM

[执行器变更](https://github.com/Nelaric/UnrealModFramework/commit/d0854a8760de38c5ebe595d2c3ef23b5c8a27f87)替换了原生 Mod 加载流程。当前[源文件收集器](../UnrealPlugins/ModFramework/Tools/Source/SDK/Templates/DevelopmentEditor/Private/Packaging/ModNativeSources.cpp)会拒绝旧入口和 ABI 头文件引用。仓库仍可能保留原生映像检查代码和宿主共用 ABI 定义。

1. 从源码开始，移除 Mod 内的 `UMF_OpenGameInstanceV0`、手动管理的宿主与会话表以及对 `ModExtensionABI.h` 的直接包含。重命名或重新封装无法转换 DLL、SO 及 Dylib 载荷。
2. 持久状态放入 `UModInstance` 的直接子类。World 实现直接继承公开的 SDK 父类。用生成的覆写取代手动回调，将共用逻辑抽为辅助类。旧 `ReflectNativeMod` 流程改用 SDK 反射访问 Mod 自有对象，通过导出调用访问游戏。
3. 替换操作系统访问、UE 指针和依赖异常的控制流。当前生成的类体使用 `ThisClass` 与 `Super`，旧名称为 `UMFThis` 与 `UMFSuper`。重新生成头文件，用 SDK 随附的编译器重建。[WASM 示例](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#wasm)

## 蓝图与内容升级

将每个扩展的直接父类改为获准的 SDK 类。用行为成员节点替代源对象获取和静态调用。重新编译图表并 Cook 内容。保留**作者工程** `DefaultGame.ini` 中的 `[Mod] Guid`。按名称引用的依赖改用 GUID，内容声明使用作者工程的 `/Game/` 软路径。使用更新后的 SDK 重建每个目标。

游戏团队应审查新归档摘要、更新固定规则并在新进程中验证玩法触发点。在存档和联机身份具备迁移路径前保留旧版。[安全](Security.zh-CN.md) · [游戏接入](GameDeveloperGuide.zh-CN.md)
