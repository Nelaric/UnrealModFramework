<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Troubleshooting.md) | 简体中文

# 故障排查

[文档首页](README.zh-CN.md) · [常见问题](FAQ.zh-CN.md) · [游戏接入](GameDeveloperGuide.zh-CN.md) · [Mod 作者指南](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)

排查时先从最早报错的那一步查起——打包、加载、准备 World 和玩法执行各自都有独立的日志和错误码。

[日志](#日志) · [编辑器与 SDK](#编辑器与-sdk) · [打包](#打包) · [加载](#加载) · [玩法](#玩法) · [多人游戏](#多人游戏)

## 日志

| 环节 | 查看位置 |
| --- | --- |
| 生成 SDK | 点**打开构建日志**或在游戏编辑器的输出日志里筛 `LogModFrameworkEditor`。跑通后看 `Intermediate/ModTools/DevelopmentSDK/AuthorResult.json` 和输出目录里的 `Manifest.json`。 |
| 打包 Mod | 在作者工程的 `Saved/ModPackaging/<任务>/` 下对照 `Request.json` 与 `Result.json`，再去 `Editor.log` 找第一条编译、Cook 或 `LogModPackaging` 错误。编辑器侧任务日志在 `LogModPackageEditor`。 |
| 加载归档 | 在游戏日志或 PIE 输出日志里筛 `LogModLoader`（警告通常会带数字错误码和原因），或者直接看 `GetStartupResults()` 和返回的 `FLoadResult`。 |
| 启动玩法 | 看 `LogModAPIHost`、`LogModExtensionWorld`、`LogModExtensionHost` 以及 `UModExtensionSubsystem::GetFailure()`。日志有没有开、存在哪取决于游戏自身配置（尤其是 Shipping 构建）。 |

## 编辑器与 SDK

| 现象 | 检查与处理 |
| --- | --- |
| 游戏插件启不起来 | 检查 `Plugins/ModFramework/ModFramework.uplugin`，确认 UE 只看到一份副本，且 ModTool、libclang 和目标平台的 Wasmtime 库都齐全；编译 C++ Editor 目标。单平台压缩包可能缺少其他目标的依赖。 |
| 工具栏没按钮 | 确认开的是对应工程的关卡编辑器：游戏侧靠 `ModFrameworkEditor` 出**生成 Mod SDK**，作者侧靠 `DevelopmentEditor` 出**打包Mod**。启用对应插件并重启编辑器。 |
| SDK 生成失败 | 先保存所有资产，按第一条 UBT 或 UHT 报错修。核对模块注册、Editor 目标、目录写权限以及 `[ModSDK]` 仅支持的那三个键（删掉旧 Cook 列表）。WASI SDK 33 自动准备失败时，通过 `WASI_SDK_PATH` 手动指定本地目录。 |
| 作者工程打不开或无法打包 | 必须用精确匹配的 Editor 构建和配套插件，并放在独立工程里。工程名须与 `.uproject` 主名一致，以 ASCII 字母开头，不超过 64 个 ASCII 字母、数字或下划线，且不能和插件重名。 |
| 找不到蓝图父类或节点 | 在**所有类**里搜导出的 **Mod Behavior** 名称，检查 `Source/GameExport/Public/` 下有没有可派生的蓝图父类。继承节点要在 **Self** 上调；核对蓝图投影，换了 SDK 后记得重新编译。 |
| SDK 里少了某个 API | 确认导出模块已注册，核对 `ModExportMacros.h`、函数签名和选项；蓝图导出要接通 Hook/Event 节点并编译保存。重编宿主、重新生成 SDK，再跟装进作者工程的那份比对。 |

[安装](GameDeveloperGuide.zh-CN.md#安装-modframework) · [工具路径](Reference/Tools.zh-CN.md) · [配置](Reference/Configuration.zh-CN.md)

## 打包

- **找不到内容或实现**：先保存资产，或在 `Source/<模块>/` 下包含公开 SDK 头文件。扩展类必须是直接继承 SDK 父类的具体类；包含仅限 UE 侧的头文件可能导致源文件被跳过。
- **WASM 编译或链接报错**：确认 `Native/Include/SDK/Public/ModWasmTypes.json` 与 `Resources/Toolchains/Wasm/` 配套，并把 `.generated.h` 放在最后包含。排查无参覆写、被禁的系统导入、C++ 异常以及原生 UE 依赖。见[原生代码迁移](Migration.zh-CN.md)。
- **Lua 脚本未被识别或提示找不到 SDK 覆写**。确认 SDK 含有 `Resources/Authoring/<key>/Generated/Game.lua`。把 UTF-8 源文件保存在 `Scripts/Lua/`，扩展名使用小写 `.lua`。至少声明一个 SDK 回调，例如 `function ModInstance:OnModLoadCompleted()`，或提供一个服务。检查是否有局部变量遮蔽了 SDK 表名。
- **意外弹出目标选择器或 Cook 失败**：哪怕只存了一张模板地图，工程也会变成内容包。核对[目标矩阵](Compatibility.zh-CN.md)、本地 UE 平台支持和平台 SDK，修掉断引用，并确保工作目录可写、输出路径位于 `Content/` 和 SDK 资源之外。
- **清单被拒**：使用 schema 版本 3、已发布 ID、互不重复的 GUID 和匹配签名；引用的 `/Game/` 对象必须是本次迁移里已保存的资产；手动订阅需要补全对应的 `contracts`。

## 加载

**扫不到包**：检查[游戏 Mod 目录](GameDeveloperGuide.zh-CN.md#安装与准入-mod-包)、确认 `.mod` 放在顶层目录，再核对当前配置方案和 `bLoadAtStartup`。只要绑定了启动来源，哪怕返回空列表也会盖掉本地扫描。测试替换版本时直接重启进程。

结合 [ModLoader.h 中的 ELoadError](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModLoader.h) 与 `Detail` 排查：

| 结果 | 处理方式 |
| --- | --- |
| `Untrusted` | 从 `FLoadResult::Detail` 读取缺少的权限名。把 Mod 声明的必需权限、提供服务所需的权限与 `FLoadPolicy::Grants` 中该 ID 的授权对照。见[权限说明](Security.zh-CN.md)。 |
| `BackendUnavailable` | 确认开启了 Pak 支持；Windows Editor 里打开 **Allow Cooked Content in the Editor**，去掉 `-NoPak`，按需加 `-UsePaks`（Pak）或 `-UsePaks -UseIoStore`（IoStore），并确认 PIE 还在运行。只有松散文件后端挂不了 IoStore。 |
| `Incompatible` | 核对游戏 ID、基础发行版、SDK 和签名，确认游戏包含所有必需的执行器。含 Cooked 内容时再核对 UE 补丁号、Cook 平台、架构和后端。 |
| `InvalidPolicy` | 检查准备超时和运行时选包策略中的 GUID、版本及摘要格式。 |
| `NotSelected` | 检查内置扫描的 `bEnableAllMods`，或核对当前配置方案和运行时选包策略。 |
| `InputUnavailable`、`InvalidArchive`、`IntegrityFailure` | 检查文件可读性、下载是否完整、格式和摘要，从可信渠道重新下载原文件。 |
| `LimitExceeded`、`TimedOut`、`CacheFailure` | 对照报出的上限、准备耗时、磁盘空间和缓存权限，必要时减小包体积或数量。 |
| `Conflict`、`PlanRejected` | 解决包根冲突、修订冲突、缺依赖、版本范围不符、互斥声明或循环依赖，并把整组包一起提交。 |
| `InvalidContainer`、`MountFailed` | 带上资产注册表重新 Cook，检查命名空间、容器是否未加密以及包可见性；流输入需支持定位并恢复原位置。 |
| `WrongThread`、`Busy`、`RestartRequired` | 在 Game Thread 且没有其他加载进行时调用；按提示等固定会话结束，要求重启时重启游戏。 |

## 玩法

**动态内容槽仍显示原模型。** 以 [`Body/Hero`](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md#mod-作者的资源约定) 为例，确认入包资产相对 Mod 包根的路径为 `UMF/Slots/Body/Hero.Hero`，且 `requiredGrants` 中有 `Content.Body`。如果 `GetCandidates()` 为空，检查已入包的蓝图或资产是否在运行时引用了模型。若已有候选，检查同名核心槽决议、最低 `LoadRank` 并列和资产类型。World 就绪前的一次性查询会返回原模型。持续绑定能稍后更新成员，游戏仍需将成员值应用到可见组件。

- **资产不可用**：核对 `packageRoot` 与 GUID，查 `ResolveContent` 的状态、候选项、动作权限、回退项和资产类，同时确认游戏侧确实消费了胜出条目。
- **已挂载但没生效**：检查会话选包和 `Prepare`。状态是 `NotReady` 就去读 World 失败详情，并确认游戏包含所需执行器和对应的 `GameExport` 宿主类。
- **Hook 或 Event 没触发**：确保是在 World 就绪之后才触发标记方法或接通节点。核对源类型、权威端、阶段、覆写名和签名；排队 Event 的源对象要活到投递 Tick；包装者续调恰好一次，绝不重放已提交的操作。
- **调用失败**：`BindingExpired` 或 `ObjectUnavailable` 说明需要重拿绑定；`ReadOnly`、`ScopeMismatch`、`PermissionDenied` 查接收者和授权策略；`QueueFull` 说明队列满了没入队，需要降频。

## 多人游戏

使用[便捷联机接口](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md#联机)时，先区分登录阶段的身份拒绝和 `PostLogin` 后的断开。后者应比对双方实际加载的地图、动态资产路径、所需权限和配置方案里的加载顺序。以下步骤适用于核心握手流程。

比对双方的握手协议、游戏基础版本、基础注册表摘要、生成契约和 Mod GUID 顺序。`MakeLoginOption` 返回空时，检查发行元数据里是否有有效的 `baseRegistrySha256`。再依次检查登录校验、待处理连接、地图、客户端 `ExpectedGameplayDigest`、就绪状态以及 Join 前确认，重试前记得重置旧握手状态。见[接入顺序](GameDeveloperGuide.zh-CN.md#存档与多人游戏)。

[提 Issue](https://github.com/Nelaric/UnrealModFramework/issues/new/choose) 时请附上第一条错误和上下文日志、复现步骤、框架修订、游戏和 SDK 版本、UE 构建、平台、构建配置、内容后端及 Mod ID，并删掉凭据与个人信息。
