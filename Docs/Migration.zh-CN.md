<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Migration.md) | 简体中文

# 迁移游戏接入与 Mod

[文档首页](README.zh-CN.md) · [兼容性](Compatibility.zh-CN.md) · [配置](Reference/Configuration.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

按旧工程的实际情况挑对应条目处理即可。动手前先切到安装版本对应的 Git 标签看文档，并留一份当前能正常跑的游戏、SDK、Mod 源码、GUID 和存档备份。下面提到的历史名称只用来定位迁移场景，不代表版本演进时间线。

## 游戏工程

**项目设置只控制通用加载行为。** `[ModLoader]` 下的 `EnabledMods`、`RequiredMods`、`PinnedArchives` 和 `PinnedVersions` 已停止生效。如果旧配置用这些键限制了加载范围，升级前请把选择移到玩家配置方案或运行时的 `FLoadPolicy::Selection`。内置扫描默认会选中所有合格包。

**联机和读档按 GUID 识别 Mod。** 删除旧的 `GameplayReleases` 和 `NetworkBaseCompatibilitySha256` 配置。握手协议已升级到 1，客户端与服务端需一起升级，游戏发行元数据中的 `baseRegistrySha256` 必须有效且两端一致。版本号不同的同一 Mod 仍可能通过握手，需要精确版本时请通过运行时选包策略限制。旧存档的发行字段仍可读取，数据块迁移规则保持不变。

如果使用了 `FLoadPolicy::GameplayReleases`、`FMountedPackage::GameplayRelease`、`FWorldPolicy::GameplayReleaseId` 或 `FModSavePolicy::AcceptOlderMod`，移除对这些成员的引用并重新编译相关宿主模块。此次变更无需重新生成作者 SDK 或重打 Mod。

**归档审批改由游戏自行实现。** 加载器不再读取 `[ModLoader]` 下的 `TrustedPackageSha256` 和 `bEnforcePackageAllowlist`。即使以前两个键都没设置，升级后选中的 Cooked 包也无需固定摘要即可加载。依赖审批的游戏请在部署新版前[为所有加载入口实施自己的规则](Security.zh-CN.md#游戏需要审批时)。

移除这两个配置键和对 `FLoadPolicy` 同名成员的引用，重新编译使用该结构的模块。仅此变更无需重打已有 Mod。

| 旧接入方式 | 当前操作 |
| --- | --- |
| `ModRuntime` 插件 | 把描述文件里的引用改成 `ModFramework`，旧目录移出 UE 插件搜索路径，并装上一套匹配的工具发行物。 |
| 独立的 `ModDistributionSteam`、`ModDistributionModio` 或 `ModDistributionNexus` 插件 | 还需要的话就启用同级的 `ModExtensions_Distribution` 并保留对应模块依赖；如果打算停用，先核对本地放置目录和启动发现策略。 |
| `DefaultGame.ini` 里的 Mod 配置 | 把 `[ModLoader]`、`[ModExportMetadata]`、`[ModDistribution]`、平台实例节和 `[ModManagement]` 迁到 `Config/DefaultGameMod.ini`（保留数组操作符），UE 工程身份和打包配置仍留在 `DefaultGame.ini`。 |
| `Config/ModSDK.json` 或旧 Cook 列表 | `[ModSDK]` 只留 `PluginName`、`SDKVersion` 和 `NativeNamespace`，去掉 `ModCookTargets`——现在由作者打包时逐个选目标。 |
| 旧宿主子系统模块路径 | `UModAPIHostSubsystem` 和 `UModExtensionSubsystem` 现归 `ModEnv` 提供；若有序列化引用，更新为 `/Script/ModEnv.ModAPIHostSubsystem` 和 `/Script/ModEnv.ModExtensionSubsystem`。 |
| 分散的旧工具入口 | 统一改用 [ModTool 命令组](Reference/Tools.zh-CN.md)，把目标输入和 SDK 产物一起重生成（部分中间目录可能仍沿用旧名字）。 |

API 或 Hook 方法改名时，只有在签名和语义完全等价的情况下才用 `CompatibleNames`；一旦有破坏性改动，就分配新契约 ID 或补兼容适配层，重建 Editor 和 Game、发布新 SDK，并把权限和发行范围变动通知到作者。

## 从原生库迁移到 WASM

[这次执行器变更](https://github.com/Nelaric/UnrealModFramework/commit/d0854a8760de38c5ebe595d2c3ef23b5c8a27f87)替代了原来的原生动态库加载路线，目前的[源文件收集器](../UnrealPlugins/ModFramework/Tools/Source/SDK/Templates/DevelopmentEditor/Private/Packaging/ModNativeSources.cpp)会直接拒掉旧入口和 ABI 头文件包含（仓库里仍可能留着部分原生映像检查代码和宿主共用 ABI 定义）。

1. 回到源码改：删掉 Mod 里的 `UMF_OpenGameInstanceV0`、手写的宿主/会话表以及 `#include "ModExtensionABI.h"`——旧的 DLL、SO 或 Dylib 没法靠改名或重新打包迁移。
2. 持久状态放进 `UModInstance` 的直接子类，World 实现改为直接继承公开 SDK 父类，用自动生成的覆写替代手动回调，公共逻辑抽进辅助类。旧的 `ReflectNativeMod` 改成用 SDK 反射访问 Mod 自有对象、用导出接口访问游戏。
3. 替换掉系统 API 调用、原生 UE 指针和异常控制流。现在生成的类体用的是 `ThisClass` 和 `Super`（不再是 `UMFThis` 和 `UMFSuper`）。重生成头文件后，用 SDK 自带的编译器重编即可。见[WASM 示例](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#wasm)。

## 蓝图与内容升级

把每个扩展蓝图的直接父类改成获准的 SDK 类，用行为成员节点换掉原来的源对象获取和静态调用，重新编译蓝图并 Cook 资产。保留**作者工程** `DefaultGame.ini` 里的 `[Mod] Guid` 不变，把按名称写的依赖换成 GUID，内容声明里改用作者工程的 `/Game/` 软路径，然后用新 SDK 重打所有目标平台。

如果固定了归档或版本，切换发行物时记得更新固定项，并在全新进程里验证玩法触发点。在存档和联机身份具备明确迁移方案前，先保留上一版。参见[安全](Security.zh-CN.md)和[游戏接入](GameDeveloperGuide.zh-CN.md)。
