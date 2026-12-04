<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Tools.md) | 简体中文

# 工具

使用与 ModRuntime 同批交付的工具。从仓库构建时，按[工具准备](DevelopmentWorkflow.zh-CN.md#工具准备)操作。在具备完整匹配构建环境和目标 SDK 的机器上执行 UE 构建。每次宿主构建调用选择一个目标配置和架构。

## ModHeaderTool (MHT)

UHT 适配器为活动 UE 目标运行 MHT。MHT 按目标校验 C++ 和已保存的蓝图导出，并提供公开契约和匹配的宿主产物。导出不完整或不受支持时停止生成。扫描报告用于诊断，宿主构建需要生成产物清单。

使用工程运行以下只读诊断。`scan` 还需要匹配的 Editor 导出生成的元数据选项 JSON。

~~~text
ModHeaderTool discover <game.uproject>
ModHeaderTool scan <game.uproject> <MetadataOptions.json>
~~~

`discover` 报告选中的模块及导出标记是否存在。`scan` 报告声明与选项诊断。UHT 自动定位 MHT 和随包提供的 libclang。使用本地工具安装时，`UMF_MHT_EXECUTABLE`、`UMF_MHT_LIBCLANG` 和 `UMF_MHT_CLANG_RESOURCE_DIR` 须指向所选可执行文件及配套库和资源目录。

## ModSourceTool (MST)

构建过程运行 MST 准备 C++ Hook 源码并分析导出的源级失败。提供活动工具链可以分析的源码。在报告的声明或返回位置处理错误。工具可从发行物自动定位。需要选择本地安装时使用 `UMF_MOD_SOURCE_TOOL_EXECUTABLE`。

## ModBuildTool (MBT)

构建含导出的宿主时，指定工程、匹配的 UE 安装及确切的 UE 目标组合。为 Game 目标和每个所需发行组合分别执行。以下示例构建 Windows x64 Development Editor。

~~~text
ModBuildTool build-project-host --engine "C:/UE_5.6/Engine" --project "D:/Game/MyGame.uproject" --target MyGameEditor --platform Win64 --configuration Development --architecture x64
~~~

命令构建实际 UE 目标，并校验受支持目标的生成宿主链接。修正过期输入或不受支持的声明后再使用产物。独立宿主归档支持 x64 和 ARM64 的 COFF、ELF 和薄 Mach-O，要求匹配的编译器输入。该路径不支持 LTO、预编译头、Unity Build、C++ Modules 或 Header Units。链接校验确认构建关联。实际行为须在游戏中验证。

## ModSDKTool (MDT)

构建原生 Development Editor 和 SDK 要覆盖的 Game 目标后，在游戏 `.uproject` 所在目录运行 `plan` 和 `build`。MDT 使用活动的 UE 记录和完整目标契约。`plan` 检查 SDK 输入。`build` 将通过校验的版本化 Bundle 发布到 `Intermediate/ModTools/ModSDKTool/<插件名>/<SDK 版本>`。相同输入可复用已校验的 Bundle。变更输入后进行版本化发布时使用新的 SDK 版本。

~~~text
ModSDKTool plan
ModSDKTool build
ModSDKTool inspect --bundle <bundle-directory>
~~~

`inspect` 校验已发布的 Bundle，并报告其身份和能力。制作插件的 **工具 → Mod SDK** 可使用相同输入为选定的游戏工程规划或构建 SDK。`build-development` 执行无界面的宿主与 SDK 流程，并校验使用生成 Runtime 链接的 Game。它需要匹配的 C++ 工程和包含 AutomationTool 的完整 UE 构建工具。

~~~text
ModSDKTool build-development --engine <UE-installation> --project <game.uproject>
~~~

为指定 Editor 构建独立制作插件时，提供匹配的 .NET 宿主、UAT 程序集、模块记录、架构和 MBT。在目标 Editor 平台的机器上执行。输出为包路径下可独立安装的插件。替换要求文件系统支持目录原子发布。游戏专属 SDK 是独立插件。

~~~text
ModSDKTool build-editor --package <plugin-directory> --dotnet <dotnet> --automation-tool <AutomationTool.dll> --editor-modules <UnrealEditor.modules> --architecture <x64-or-arm64> --mbt <ModBuildTool>
~~~

游戏 Editor 自动运行其 SDK 任务。发行方的工作节点执行发行校验，将 SDK 与 Cooked 游戏绑定并写入游戏发行身份。 [游戏接入](GameIntegration.zh-CN.md) · [发行流程](ModPackaging.zh-CN.md)

## 打包入口

发行方运行打包节点和服务脚本。制作编辑器自行提交构建，并提供无界面 Commandlet。游戏端的 `ModInspectCook` Commandlet 可检查 Cooked 输入，无需安装。 [发行命令](ModPackaging.zh-CN.md#部署构建服务) · [作者命令](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#无界面打包)
