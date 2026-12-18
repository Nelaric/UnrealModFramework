<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Security.md) | 简体中文

# 信任、权限与隔离

[文档首页](README.zh-CN.md) · [加载器设置](Reference/Configuration.zh-CN.md#modloader) · [框架设计](Design.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

作者 SDK、下载的归档和运行中 Mod 可使用的能力需要分别判断。作者插件运行在编辑器中，包含宿主工具，请从游戏方可信渠道获取。针对已打包 WASM 程序的限制无法保护运行插件的编辑器。

## 游戏接收包之前

1. **核实来源**。游戏决定信任哪些平台、会话、导入或本地渠道。通过相应渠道确认发行方。GUID 和版本用于识别修订，不能认证发行方。
2. **检查完整性**。`InspectArchive` 可在挂载前检查文件结构、载荷摘要与发行兼容性。应将整包 SHA-256 与独立批准的值比较。同一不可信下载提供的摘要即使匹配也只能说明内容一致。
3. **应用策略**。将已批准的归档和授权策略交给加载器，随后检查加载结果与 World 就绪状态。每次修订及各目标都应分别审查。

## 归档审批

`TrustedPackageSha256` 是整包摘要列表。`PinnedArchives` 可将某个 Mod ID 固定到确切摘要。先执行通用检查。即使包只声明数据，仍会执行 Cooked 内容检查。[准入实现](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Private/ModPackageArchive.cpp)

| `bEnforcePackageAllowlist` | 纯 WASM | Cooked 资产、蓝图或混合包 |
| --- | --- | --- |
| 未设置，名单为空 | 无需摘要审批 | 需要精确归档固定 |
| 未设置，名单非空 | 必须在名单内 | 必须在名单内 |
| `True` | 必须在名单内 | 即使已固定也必须在名单内 |
| `False` | 无通用摘要要求 | 名单内摘要或精确归档固定 |

其他选择与兼容性检查仍有效。固定版本不能批准 Cooked 归档。`Untrusted` 也可能表示缺少必需权限。修改配置前先读取 `FLoadResult::Detail`。

## 谁授予权限

- `APIPermissions` 提供导出声明可用的名称，Mod 清单的 `requiredGrants` 列出前置条件。两者均不授予权限。敏感决策和校验留在游戏端。只读视图限制通过该绑定进行修改。
- 加载时，`FLoadPolicy::Grants` 空映射使用已发布能力。映射非空时，缺少条目的 Mod 没有授权。显式空集合将该 Mod 限制为无需授权的操作。缺少必需权限或服务提供权限可能导致归档被拒绝。
- `StartExtensionSession` 可以按 Mod 覆盖准入时的限制，未列出的 ID 继承加载策略。首次显式 `Prepare` 若负责打开会话，可传入 `FWorldPolicy::Grants`。后续 World 复用会话。让覆盖策略与准入决策一致。[会话选择](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModEnv/Private/ModGameInstanceSession.cpp)
- 例如，要禁止某个 Mod 执行需要权限的操作，可将其规范 ID 映射到空集合。需要允许 `ScoreWrite` 时，将该名称加入相应 ID 的集合，并确保 API 声明要求该权限。玩法代码仍须校验具体改分请求。

## 执行边界

**WASM** 使用 Wasmtime 的 Pulley 执行，具有非共享线性内存、传输上限、燃料与调用额度。宿主接受 `umf.v1` 中的 `invoke` 和 `next` 导入，检查调用方、回调帧和操作。没有通用 WASI 文件、进程或网络接口。仍需审查宿主操作的间接访问、资源开销和副作用。陷阱无法撤销已提交的玩法效果。

**蓝图和资产**由 UE 执行或加载。图表可达的引擎函数库、加载过程中的对象创建、异常内容和高开销资产处理均处于 WASM 沙箱之外。应限制来源与资产类型，审查确切归档并验收 Cooked 后端。混合包同时具备两类风险。

联机时比较获准的玩法身份，并要求就绪计划确认。身份认证、权威判定、复制及存档校验由游戏掌控。分享日志时去除凭据、私有下载链接及个人信息。
