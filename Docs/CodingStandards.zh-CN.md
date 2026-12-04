<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](CodingStandards.md) | 简体中文

# 编码规范

同时遵循项目规则和 Epic 的 Unreal C++ 规范。发现冲突时先报告具体条款。项目例外须说明原因、适用范围和替代方案，并经维护者批准。Epic 要求仍然适用。 [Epic C++ 编码规范](https://dev.epicgames.com/documentation/unreal-engine/epic-cplusplus-coding-standard-for-unreal-engine)

## C++ 与模块边界

- 项目自有的非反射 C++ 接口和类型使用 `Mod::`。反射类型在全局作用域声明，并保留 Unreal 类型前缀。全局名称可用 `Nelaric` 前缀，`Mod::` 内省略此前缀。检查与引擎及项目名称的冲突。
- 所有项目自有 `UCLASS` 显式使用 `MinimalAPI`，包括私有、Editor 及测试类。仅导出跨模块所需的单个非内联成员。反射类声明禁止使用类级 `*_API` 宏。仅为受支持的使用场景开放蓝图入口。
- 公共头文件可独立包含，依赖限于声明所需。具体集成、供应商 SDK 及实现头文件放在私有或可选模块。仅当公共头文件需要时，才在 `.Build.cs` 中将依赖声明为公开。Runtime 独立于 Editor 和游戏专属模块，禁止循环依赖。新增模块须说明职责、直接依赖和支持的目标。 [架构](Architecture.zh-CN.md)
- 面向 UE 的接口使用 UE 类型，独立原生扩展使用已发布的 C ABI 类型。优先选用类型化常量和窄接口。新增项目宏须说明理由并遵守 Epic 命名规则。C++ 使用 clang-format，UE C# 构建脚本使用 CSharpier。 [仓库检查](DevelopmentWorkflow.zh-CN.md#本地检查)

## 公共 API 与 Doxygen

- 明确所有权、调用线程、回调线程、作用域及关闭行为。异步终态回调默认在 Game Thread 执行。提供取消句柄和有界工作，并在相应回调已提供时只执行一次终态回调。说明工作已提交时的取消语义。在异步执行和清理期间保障对象生命周期。
- 无效外部输入、不兼容数据及 I/O 失败返回结构化的稳定错误。断言用于内部不变量。审查公共 API、包或原生 ABI 时说明可观察副作用和版本变化。
- 将消费者入口放在类开头及反射宏之后的首个 `public:` 区段。若类还暴露框架集成和 Unreal 生命周期方法，将它们放在紧随其后的第二个 `public:` 区段，两者之间不得有其他访问说明符。实现细节保持私有或受保护。内部集成约定不授予权限。
- 公共头文件在版权声明后加入 Doxygen `@file`。使用英文记录消费者访问面，包括蓝图入口、类型、值及消费者或派生类依赖的声明。按需说明所有权、线程、生命周期、参数、结果、失败及取消。契约记录在声明处。注释形式和长度以检查脚本为准。 [公共文档检查](../Scripts/check_public_docs.py) · [Doxygen 风格检查](../Scripts/check_doxygen_style.py)

## 运行成本与安全

Tick、网络回调和其他高频路径禁止阻塞 I/O。为分配、工作量、队列、超时和重试设置上限。仅重试可安全重复的操作，并在支持时向下游传播取消。保留 UE 复制路径，在所有者关闭前停止回调。高频路径的例外须记录理由及代价。

Mod 文件、配置和远端输入均视为不受信任。在适当边界校验限额、路径、身份和授权。日志和分发产物禁止包含凭据及个人数据。敏感操作须验证授权并留下不含秘密材料的审计记录。项目自定义控制台命令使用 `ng.` 前缀。

## Python

- 遵循锁定的 Ruff 配置和支持的解释器。CI 使用 Python 3.12。打包脚本和 `TestSuite/TestMods/Source/AuthorAssets.py` 支持 Python 3.11。保留已有对外入口和测试 ID 的命名。 [Ruff 配置](../ruff.toml)
- 采用 Python 通用命名，为新增或变更的公共接口标注准确的输入和结果类型。仅在契约确实允许任意值时使用 `Any`。以清晰英文描述可观察的契约，文档字符串遵循 PEP 257。使用显式导入，通配导入和 Ruff 抑制须说明理由。优先使用标准库。 [PEP 8](https://peps.python.org/pep-0008/) · [PEP 257](https://peps.python.org/pep-0257/)
- 将命令入口逻辑放在模块入口保护下的 `main()` 中。明确文本编码，以上下文管理器关闭资源，在适当边界处理错误。命令失败时返回非零状态并将诊断输出到标准错误。保持命令行行为和退出码稳定。子进程参数用序列，仅在需要其语义时使用 Shell。
- 现有 Python 单元测试使用 `unittest`，TestSuite 沿用已有发现约定。覆盖可观察行为及相关失败和边界情形。采用新测试框架须经维护者批准。 [开发流程](DevelopmentWorkflow.zh-CN.md#运行-testsuite)

## 版权与文件

每个项目自有文件在最早允许的注释位置使用 `Copyright (c) <首次发布日期的年份> Nelaric Contributors`。必要的 shebang 或指令保留在首行。保留现有许可证文本和第三方声明。禁止注释的严格格式使用仓库声明记录归属。编码、换行及 BOM 以仓库的 EditorConfig 和文本检查为准。 [EditorConfig](../.editorconfig) · [文本检查](../Scripts/check_text.py) · [版权声明](../NOTICE.md)
