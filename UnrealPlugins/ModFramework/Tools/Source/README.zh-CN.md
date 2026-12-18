<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# ModTool 源码

`App/Application.cpp` 负责 `ModTool <group> <command>` 的命令分发、帮助文本和参数解析。每个命令组处理其后面的参数并返回退出码；结构化结果写到 stdout 或指定结果文件，进度日志打到 stderr。

| 目录 | 职责 |
| --- | --- |
| `App/` | 命令路由、参数校验和结果输出。 |
| `Analysis/Declarations/` | 扫描导出标记、解析当前 UBT 声明，并输出契约、宿主桥接和客户端 ABI。 |
| `Analysis/Hooks/` | 分析翻译单元并生成 Hook 源码改写。 |
| `HostBuild/` | 记录并校验 Editor 元数据、调起 UBT 以及验证链接后的宿主二进制。 |
| `SDK/` | 校验契约与目标产物、构建 SDK 并发布验过的包。 |
| `Workflows/` | 编排从命令行或运行中 Editor 发起的多步 SDK 构建。 |
| `Execution/` | 管理任务依赖、结果所有权、失败传播和并发上限。 |
| `Common/` 和 `Contracts/` | 公共文件/哈希工具以及 Hook 源码交换格式。 |

## 执行与产物

每个分析任务一次只持有一个 libclang 索引和翻译单元。声明绑定按输入顺序更新共享模型，Hook 分析在模块边界汇总。`Execution/WorkflowPlan.cpp` 用 Taskflow 调度任务图：读输出前先声明对生产任务的依赖，上游失败会跳过下游，不相关的任务跑完后再把首个错误抛回给调用方。

SDK 构建基于校验通过的元数据和生成产物。发布时先写完所有文件并通过最终检查，再提交清单；刷新已有 SDK 时还会记恢复日志，防止中途打断把旧 SDK 搞坏。

## 目标生成

`header generate` 在 `Analysis/Declarations/Generation/TargetGeneration.cpp` 里读取 UHT 请求。声明分析先建出解析好的 `APIExport` 模型，再交给渲染器生成宿主桥接、作者 SDK 投影和客户端 ABI；产物清单同时记录输入指纹与生成的编译单元。

## 产物格式

生成产物清单、SDK 契约和客户端 ABI 各自有独立的格式标签（当前均为版本 0），统一定义在 [ArtifactProtocol.h](Contracts/ArtifactProtocol.h)。SDK 构建时会按选定目标校验它们；更新 `ModTool` 后请同步重生成构建输入和 SDK。

## 构建输入

CMake 入口在上一级目录，目标配置和资源嵌入脚本放在 `../cmake/`，构建脚本把成品输出到 `../build/`。`Platform/` 封装原生工具的宿主机、二进制格式和编译器适配。

`SDK/Templates/` 放的是嵌入作者 SDK 的 C++ 源码与头文件，资源清单把打包路径映射到模板、两份作者指南和共用格式头；UHT 自己则直接从运行时 HAL 模块编译平台适配器。[构建入口](../CMakeLists.txt) · [资源清单](../ModSDKTool/Resources/DevelopmentEditor/Files.cmake)

C++ 客体构建产出 `Code/Main.wasm`，生成的 WASM 声明要和 [ModWasmProtocol.h](../../Source/Runtime/ModHost/ModWASM/Public/ModWasmProtocol.h) 保持对齐。UE 客户端 ABI、UMFMOD 归档、WASM 传输协议和扩展清单各自独立维护版本号。原生映像检查命令不提供客体加载路径。

在独立作者插件里请直接看插件描述文件旁的 README；在框架仓库内可以查阅[文件与命令](../../../../Docs/Reference/Tools.zh-CN.md)和[作者指南](../ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)。
