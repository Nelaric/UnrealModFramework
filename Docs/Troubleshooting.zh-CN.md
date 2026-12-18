<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Troubleshooting.md) | 简体中文

# 故障排查

[文档首页](README.zh-CN.md) · [常见问题](FAQ.zh-CN.md) · [游戏接入](GameDeveloperGuide.zh-CN.md) · [Mod 作者指南](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)

从最早失败的一步入手。打包、加载、准备 World 和实际触发玩法操作各有独立的诊断信息。

[日志](#日志) · [编辑器与 SDK](#编辑器与-sdk) · [打包](#打包) · [加载](#加载) · [玩法](#玩法) · [多人游戏](#多人游戏)

## 日志

| 环节 | 应查看的信息 |
| --- | --- |
| 生成 SDK | 使用**打开构建日志**或游戏编辑器的输出日志，筛选 `LogModFrameworkEditor`。成功后查看 `Intermediate/ModTools/DevelopmentSDK/AuthorResult.json` 及输出目录的 `Manifest.json`。 |
| 打包 Mod | 在作者工程的 `Saved/ModPackaging/<任务>/` 对照 `Request.json` 与 `Result.json`。在 `Editor.log` 查找首个编译、Cook 或 `LogModPackaging` 错误。编辑器通过 `LogModPackageEditor` 报告任务。 |
| 加载归档 | 在游戏日志或 PIE 输出日志筛选 `LogModLoader`。警告可能显示数字错误码和详情。查看 `GetStartupResults()` 或返回的 `FLoadResult`。 |
| 启动玩法 | 查看 `LogModAPIHost`、`LogModExtensionWorld`、`LogModExtensionHost` 和 `UModExtensionSubsystem::GetFailure()`。日志可用性和保存位置取决于游戏，尤其是 Shipping 版本。 |

## 编辑器与 SDK

| 现象 | 检查与处理 |
| --- | --- |
| 游戏插件无法启用 | 核对 `Plugins/ModFramework/ModFramework.uplugin`、安装副本唯一性、工具、libclang 和目标 Wasmtime 库。构建 C++ Editor 目标。单平台包可能缺少其他目标的依赖。 |
| 工具栏缺失 | 在正确工程打开关卡编辑器。游戏用 `ModFrameworkEditor` 提供**生成 Mod SDK**，作者用 `DevelopmentEditor` 提供**打包Mod**。启用对应插件并重启。 |
| SDK 生成失败 | 保存资产，检查首个 UBT 或 UHT 错误。核对模块注册、Editor 目标、写入权限及 `[ModSDK]` 支持的三个键。省略旧 Cook 列表。工具链准备失败时通过 `WASI_SDK_PATH` 指定 WASI SDK 33。 |
| 作者工程无法打开或打包 | 使用匹配的 Editor 构建和配套插件，创建独立工程。工程名须匹配 `.uproject` 文件主名，以 ASCII 字母开头，最多 64 个 ASCII 字母、数字或下划线，且不与插件重名。 |
| 缺蓝图父类或节点 | 在**所有类**搜索导出的 **Mod Behavior** 名称。检查 `Source/GameExport/Public/` 中可派生蓝图的父类。在 **Self** 上使用继承节点。核对蓝图投影，更换 SDK 后重新编译。 |
| SDK 缺 API | 注册游戏导出模块，核对 `ModExportMacros.h`、签名和选项。图表需接通 Hook/Event 节点并编译保存。重建并重新生成，对照安装的 SDK。 |

[安装](GameDeveloperGuide.zh-CN.md#安装-modframework) · [工具路径](Reference/Tools.zh-CN.md) · [配置](Reference/Configuration.zh-CN.md)

## 打包

- **未发现内容或实现**时，保存资产或在 `Source/<模块>/` 下包含公开 SDK 头文件。使用直接继承 SDK 父类的具体类。仅限 UE 的头文件可能导致源文件被排除。
- **WASM 编译或链接错误**时，核对 `Native/Include/SDK/Public/ModWasmTypes.json` 与 `Resources/Toolchains/Wasm/` 是否配套。最后包含对应 `.generated.h`。检查无参覆写、禁止的系统导入、异常及原生 UE 依赖。[原生代码迁移](Migration.zh-CN.md)
- **意外出现目标选择器或 Cook 失败**时，注意保存的模板地图也会形成内容包。核对[目标矩阵](Compatibility.zh-CN.md)、UE 平台支持及平台 SDK。处理缺失引用。工作目录须可写，在 `Content/` 和 SDK 资源之外选择新输出文件。
- **清单被拒绝**时，使用版本 3、已发布 ID、互异 GUID 和匹配签名。引用参与本次迁移且已保存的 `/Game/` 对象。手动订阅需有匹配的 `contracts` 条目。

## 加载

**未发现包**时检查[游戏目录](GameDeveloperGuide.zh-CN.md#安装与准入-mod-包)、顶层 `.mod` 文件、启用方案和 `bLoadAtStartup`。启动来源即使返回空列表也会覆盖本地扫描。替换版本时使用新进程。

结合 [ModLoader.h 中的 ELoadError](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModLoader.h) 和 `Detail` 定位问题。

| 结果 | 处理方式 |
| --- | --- |
| `Untrusted` | 检查整包 `sha256`、通用许可名单、摘要固定和必需授权。固定版本或关闭通用名单均无法批准 Cooked 内容。[审批矩阵](Security.zh-CN.md) |
| `BackendUnavailable` | 确认 Pak 支持。Windows Editor 允许加载 Cooked 内容，避免 `-NoPak`，Pak 用 `-UsePaks`，IoStore 用 `-UsePaks -UseIoStore`。确认 PIE 仍在运行。仅有松散文件后端无法挂载 IoStore。 |
| `Incompatible` | 对照工程 ID、基础发行版本、SDK、签名及 WASM 协议。含资产时比较 UE 补丁号、Cook 平台、架构和后端。使用匹配 SDK 重建。 |
| `InvalidPolicy`、`NotSelected` | 核对超时、摘要格式、选择范围、必需 ID 和固定项。相同 ID 的版本固定会覆盖摘要固定。 |
| `InputUnavailable`、`InvalidArchive`、`IntegrityFailure` | 检查可读性、传输完整性、格式和摘要。从可信渠道重新获取原始文件。 |
| `LimitExceeded`、`TimedOut`、`CacheFailure` | 核对报出的限制、准备时间、存储和缓存权限。按需减少包大小或数量。 |
| `Conflict`、`PlanRejected` | 解决包根重复、修订冲突、缺失依赖、版本范围、互斥或循环问题。一并提交选定的集合。 |
| `InvalidContainer`、`MountFailed` | 携带资产注册表重新 Cook。核对命名空间、容器未加密及包可见性。流输入需能定位并恢复原位置。 |
| `WrongThread`、`Busy`、`RestartRequired` | 在游戏线程且无其他加载在途时调用。按诊断等待固定会话结束，需要重启时重启游戏。 |

## 玩法

- **资产不可用**时，对照 `packageRoot` 与 GUID。检查 `ResolveContent` 状态、候选项、动作权限、回退项及资产类。游戏须实际使用胜出条目。
- **挂载后没有效果**时，检查会话选择和 `Prepare`。出现 `NotReady` 时查看 World 失败详情。按需确认 WASM 后端或游戏中的 `GameExport` 宿主类是否齐全。
- **Hook 或 Event 未触发**时，在就绪后触发实际标记的方法或接通的节点。核对源类型、权威端、阶段、覆写名称及签名。排队 Event 的来源要存活到投递 Tick。包装者恰好续调一次，不可重放已提交的操作。
- **调用失败**时，`BindingExpired` 或 `ObjectUnavailable` 需要重新获取绑定。出现 `ReadOnly`、`ScopeMismatch` 或 `PermissionDenied` 时检查接收者与策略。`QueueFull` 表示事件未入队，需降低发布频率。

## 多人游戏

比较双方的基础注册表摘要或获准共同摘要、契约和玩法发行物。`MakeLoginOption` 为空可能说明缺少发行身份。依次检查登录校验、待处理连接、地图、客户端 `ExpectedGameplayDigest`、就绪和 Join 前的确认。重试前重置旧握手状态。[接入顺序](GameDeveloperGuide.zh-CN.md#存档与多人游戏)

[报告问题](https://github.com/Nelaric/UnrealModFramework/issues/new/choose)时附上首个错误及上文、复现步骤、框架修订、游戏和 SDK 版本、UE 构建、平台、配置、后端及 Mod ID。移除凭据和个人信息。
