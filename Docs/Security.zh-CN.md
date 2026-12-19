<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Security.md) | 简体中文

# 信任、权限与隔离

[文档首页](README.zh-CN.md) · [加载器设置](Reference/Configuration.zh-CN.md#modloader) · [框架设计](Design.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

作者 SDK、下载来的 `.mod` 归档，以及运行中 Mod 能调用的能力，这三件事的信任边界要分开看。作者插件直接跑在编辑器里而且带宿主工具，务必只从游戏方官方渠道获取——打包后 WASM 程序的沙箱限制，管不了编辑器里运行的插件。

## 默认开放社区 Mod

[加载器](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Private/ModPackageArchive.cpp)对选中的WASM、Lua、蓝图、纯资产和混合包都不要求逐包审批。本地放置、手动导入、平台下载和后续更新都遵循同一规则。玩家应从自己信任的来源安装 Mod 及其依赖。

UMF 仍会校验归档结构、载荷摘要、游戏兼容性、依赖关系和必需权限。Cooked 内容还要匹配目标平台并通过 UE 容器检查。游戏要求 Pak 签名时，签名仍须有效。GUID 和版本号标识发行版本，整包 SHA-256 标识确切文件，两者都无法证明发布者身份或保证运行安全。

## 游戏需要审批时

请在**加载前**由游戏代码执行审批。收到加载完成通知时，UE 可能已经加载了内容。

1. 用 `StartupPackageSource()` 提供启动时选中的路径，或关闭自动发现并自行控制加载。启动来源只管启动阶段，导入、依赖、更新、切换配置方案和手动加载也要应用同一套规则。
2. 用 `InspectArchive` 读取文件并计算摘要，期间不会挂载容器。需要核对确切文件时，将 `Package.ArchiveSha256` 与游戏从独立可信渠道取得的摘要比较。
3. 把选中的输入交给 `LoadPackage` 或 `LoadPackageSet`，用 `Selection.Enabled` 指定允许的 ID 集合，必要时用 `Selection.Archives` 固定确切摘要。未设置启用集合时默认选择所有合格 ID，单个固定项只约束对应 ID。加载后检查结果和 World 就绪状态。

例如，只允许 Mod A 运行时，应将启用集合明确设为只含 A。单独固定 A 的摘要仍会允许加载其他 Mod。如果 A 必需依赖 B，应先按相同规则核对 B，再把它加入集合。没有任何包获准时，将 `Selection.Enabled` 显式设为空集合。

使用过旧版归档审批设置的项目请先阅读[迁移说明](Migration.zh-CN.md)。

## 谁授予权限

- `APIPermissions` 只是给导出声明注册权限名，Mod 清单里的 `requiredGrants` 只是列出前置条件，两者本身都不会授出任何权限。敏感决策和业务校验必须留在游戏代码里；只读视图只能防止通过该绑定修改状态。
- 加载时，如果 `FLoadPolicy::Grants` 留空，默认放行所有已公开能力；一旦里面填了条目，没列出来的 Mod 就会拿到空权限集，而显式映射到空集合的 Mod 只能调用不需要权限的操作。缺必需权限或服务提供权限可能导致整个归档被拒。
- `StartExtensionSession` 可以按 Mod 覆盖准入时的限制，未列出的 ID 继续沿用加载策略；首次显式调用 `Prepare` 打开会话时，也可以传入 `FWorldPolicy::Grants`，后续 World 会复用同一会话。注意让覆盖策略与准入决策保持一致。详见[会话选择](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModEnv/Private/ModGameInstanceSession.cpp)。
- 举个例子：想禁止某个 Mod 调用任何带权限的操作，把它的规范 ID 映射到空集合即可；想放开 `ScoreWrite`，就把这个名字加进对应 ID 的集合并确保 API 声明要求了该权限，同时玩法代码里依然要校验改分请求是否合法。

## 执行边界

**WASM** 跑在 Wasmtime 的 Pulley 解释器里，受非共享线性内存、单次传输上限、燃料和调用额度约束。宿主只暴露 `umf.v1.invoke` 和 `umf.v1.next`，每次调用都校验调用方、回调帧和操作，不提供通用的 WASI 文件、进程或网络接口。即便如此，也要审查自己开放出去的宿主操作有没有间接越权、过重计算或副作用——WASM 触发陷阱后，已经提交的玩法改动是滚不回去的。

**[Lua](../UnrealPlugins/ModExtensions_Lua/README.zh-CN.md)** 为每个 Mod 在每个 GameInstance 中提供独立的解释器环境。脚本可引用包内模块，无法使用系统 I/O、原生模块或动态代码加载。嵌套回调共享最外层调用的预算，时间检查无法中断已经执行中的原生游戏方法。归档会携带脚本源码，请勿在其中保存凭据。

**蓝图和资产**直接由 UE 执行或加载。蓝图能调用的引擎函数、加载时的对象构造、畸形文件和高开销资源处理都在 WASM 沙箱之外。声明为纯数据的包和混合包里的 Cooked 内容同样存在这些风险。

联机场景要核对获准的玩法身份并要求客户端确认就绪计划，鉴权、权威判定、网络同步和存档校验全部留在游戏侧。对外分享日志前，记得把凭据、私有下载链接和个人信息抹掉。
