<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](GameIntegration.md) | 简体中文

# 游戏接入

## 安装并配置 ModRuntime

1. 获取与构建机器操作系统和架构匹配的 ModRuntime 发行物。从开发分支导出时，先[准备工具](DevelopmentWorkflow.zh-CN.md#工具准备)，再从仓库根目录运行 Windows 上的 `.\Scripts\GetDevelopmentPlugin.bat`，或 Linux、macOS 上的 `sh Scripts/GetDevelopmentPlugin.sh`。使用 `ModRuntime/Intermediate/Dist/ModRuntime/` 的产物。
2. 将发行物复制到 `<游戏>/Plugins/ModRuntime/`。在 UE C++ 工程的插件设置或 `.uproject` 中启用 `ModRuntime`。构建游戏的 Editor 目标。已有导出的工程使用[构建宿主](#构建宿主)中的命令。
3. 默认从工程模块发现导出。需要纳入插件模块或排除模块时，在 `.uproject` 旁放置 `<工程名>.modexport`。可按名称或描述文件路径选择已启用插件，排除规则可作用于整个选择或单个插件。用 MHT 核对选取结果。 [工具用法](Tools.zh-CN.md#modheadertool-mht)

~~~json
{
  "ExcludeModules": ["GameEditor"],
  "Plugins": ["Combat"]
}
~~~

在 `Config/DefaultGameMod.ini` 的 `[ModExportMetadata]` 节中增加项目专属选项，例如 `+APIPermissions=ScoreWrite`。为计划支持的能力发布稳定 ID 和权限。 [导出元数据定义](../ModRuntime/Source/Runtime/ExportMetadata/Public/ModExportMetadataSchema.h)

## 声明并接入扩展

- **C++** 包含 `ModExportMacros.h`，在支持的 UE 类型上声明公开成员。使用 `MOD_EXPORT_API` 声明可调用 API，使用 `MOD_EXPORT_HOOK` 标记真实玩法路径中的操作，或使用 `MOD_EXPORT_EVENT` 声明由游戏在事件发生时调用的发布入口。C++ 自动 Hook 的原版实现在 `.cpp` 中类外定义。使用 `NoPre`、`NoOn` 或 `NoPost` 关闭对应阶段。关闭全部三个阶段时，SDK 省略该 Hook，原版操作仍可用。 [TestSuite 导出示例](../TestSuite/Source/Common/Exports/ModTestActor.h.in)包含 API、Hook、Event 声明及 Event 的 `HostEndpoint`。
- **蓝图**在蓝图编辑器中打开 **蓝图Mod导出**，创建独立声明并设置作用域、签名和权限策略。在 API 实现图中编写实现。把 **Hook Point** 或 **Publish Event** 放入玩法图并接通执行输入，同时提供 Hook 的原版逻辑。编译并保存资产。导出会收集已保存资产中接通的 Hook 和 Event 声明。移动或重命名资产时保留已发布声明的身份。
- **运行时**通过宿主子系统为 World API 注册有效对象，并保留返回的注册凭证。准备 World 前，在扩展子系统中定义所需内容槽和允许的 Patch 锚点。调用 `Prepare`，检查就绪状态，成功后开放玩法。若使用握手或存档策略，在游戏自己的准入点接入。 [公共运行时契约](Contracts.zh-CN.md)

例如，在具备 World 身份的反射 Actor 的公开区段添加以下声明，在 `.cpp` 中实现 `ChangeScore`，并从玩法路径调用。原版实现可更新分数并返回新值。

~~~cpp
MOD_EXPORT_HOOK()
int32 ChangeScore(int32 Delta);
~~~

## 构建宿主

工程声明导出后，使用 MBT `build-project-host`，按所需平台、配置和架构构建 Editor 和 Game 目标。在安装了匹配 UE 和目标平台 SDK 的机器上执行。直接用 UBT、IDE 或 Live Coding 构建含导出的宿主时，可能收到必须使用 MBT 的提示。构建更新后的 Editor 再使用新导出。 [构建命令与限制](Tools.zh-CN.md#modbuildtool-mbt)

## 生成游戏 SDK

1. 打开匹配的游戏 Editor，选择 **工具 → 构建 Mod 开发插件**，按提示保存。当前模块过期时，任务可能请求更新并重启 Editor。修正无效或已变更的保存输入后再重试。
2. 使用 `Saved/ModTools/DevelopmentKit/<插件名>/<指纹>` 下通过校验的 Bundle。无界面构建并校验使用生成宿主 SDK 的 Game 目标时，运行 MDT `build-development`。从已有目标构建发布显式版本的 SDK 时，运行 MDT `plan` 和 `build`。 [SDK 命令](Tools.zh-CN.md#modsdktool-mdt)
3. 需要固定已发布的插件名、SDK 版本或原生命名空间时，设置 `Config/ModSDK.json`。宿主版和作者版保持公共模块及反射身份一致。将 Bundle 的 `Host/Plugins/<游戏 SDK>/` 安装到负责构建和 Cook 发行物的宿主工程。独立制作工程使用 `Plugins/` 下的两个插件。 [SDK 设置 Schema](../ModRuntime/Tools/ModSDKTool/Protocol/sdk-settings.schema.json)

## 验证与交付

用 MDT 检查 Bundle。在匹配 Editor 的干净制作工程中启用两个插件，确认能解析导出的类型和扩展 ID。端到端验证时，准备匹配的暂存游戏和作者套件，打包小型 Mod 并在该游戏中加载。检查预期的 World 行为、拒绝或不兼容场景及关闭行为。最终验证使用目标发行构建。 [发行流程](ModPackaging.zh-CN.md) · [Mod 作者指南](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)
