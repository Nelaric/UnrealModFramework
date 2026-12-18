<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# ModTool 源码

`App/Application.cpp` 负责 `ModTool <group> <command>` 的分发、帮助和参数解析。命令组接收选择器后面的参数并返回退出状态。结构化结果写入标准输出或指定结果文件，进度写入标准错误。

| 目录 | 职责 |
| --- | --- |
| `App/` | 选择命令、校验参数及报告结果。 |
| `Analysis/Declarations/` | 扫描导出标记，解析活动 UBT 声明，发布契约、宿主桥接和客户端 ABI。 |
| `Analysis/Hooks/` | 分析翻译单元，生成 Hook 源码替换。 |
| `HostBuild/` | 记录并校验 Editor 元数据，驱动 UBT 并验证链接后的宿主映像。 |
| `SDK/` | 校验契约和目标产物，构建 SDK 并发布经过核对的包。 |
| `Workflows/` | 协调命令行或运行中 Editor 发起的多步 SDK 构建。 |
| `Execution/` | 表达任务依赖、结果所有权、失败传播和并发限制。 |
| `Common/` 和 `Contracts/` | 共用文件与摘要工具及 Hook 源码交换格式。 |

## 执行与产物

每个分析任务一次拥有一个 libclang 索引和翻译单元。声明绑定按输入顺序更新共享模型，Hook 分析在各模块边界合并。Taskflow 在 `Execution/WorkflowPlan.cpp` 中调度操作。读取结果前须声明对生产任务的依赖。失败任务阻止下游执行，独立任务完成后调用方收到首个失败。

SDK 构建使用已校验的元数据和生成产物。发布流程先写入文件并完成最终检查，再提交清单。刷新当前 SDK 时保留恢复日志，以应对构建中断。

## 目标生成

`header generate` 在 `Analysis/Declarations/Generation/TargetGeneration.cpp` 中读取 UHT 请求。声明分析生成已解析的 `APIExport` 模型，渲染器用它生成宿主桥接、作者 SDK 投影和客户端 ABI。产物清单记录输入指纹及生成的编译单元。

## 产物格式

生成产物清单、SDK 契约和客户端 ABI 各有独立格式标记，当前使用版本 0。集中定义见 [ArtifactProtocol.h](Contracts/ArtifactProtocol.h)。SDK 构建对照选定目标校验内容。更新工具后同步重新生成构建输入及 SDK。

## 构建输入

CMake 入口在上一级目录，目标定义和资源嵌入逻辑在 `../cmake/` 下。构建脚本将工具发布到 `../build/`。`Platform/` 管理原生工具的宿主、二进制格式和编译器适配。

`SDK/Templates/` 存放嵌入作者 SDK 的 C++ 源码与头文件。资源清单将安装路径映射到模板、两份作者指南和共用格式头。UHT 从运行时 HAL 模块编译自己的平台适配器。[构建入口](../CMakeLists.txt) · [资源清单](../ModSDKTool/Resources/DevelopmentEditor/Files.cmake)

C++ 客体构建生成 `Code/Main.wasm`。生成的 WASM 声明须与 [ModWasmProtocol.h](../../Source/Runtime/ModHost/ModWASM/Public/ModWasmProtocol.h) 一致。UE 客户端 ABI、UMFMOD 归档、WASM 传输协议及扩展清单分别管理版本。原生映像检查命令不提供客体加载路径。

在独立作者插件中请使用插件描述文件旁的 README。在框架仓库中可查阅[文件与命令](../../../../Docs/Reference/Tools.zh-CN.md)及[作者指南](../ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)。
