<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Security.md) | 简体中文

# 信任、权限与隔离

[文档首页](README.zh-CN.md) · [加载器设置](Reference/Configuration.zh-CN.md#modloader) · [框架设计](Design.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

作者 SDK、下载来的 `.mod` 归档，以及运行中 Mod 能调用的能力，这三件事的信任边界要分开看。作者插件直接跑在编辑器里而且带宿主工具，务必只从游戏方官方渠道获取——打包后 WASM 程序的沙箱限制，管不了编辑器里运行的插件。

## 游戏接收包之前

1. **核实来源**：信任哪些下载平台、会话、导入入口或本地目录，由游戏自己决定，发布者身份也应通过对应渠道确认。GUID 和版本号只标识修订，不能用来证明谁发布的。
2. **检查完整性**：`InspectArchive` 可以在不挂载的情况下校验文件结构、载荷摘要和发行兼容性。核对整包 SHA-256 时要拿独立批准过的摘要比——跟不可信下载文件一起给过来的摘要，就算对得上也只能说明文件没传坏。
3. **应用策略**：把批准过的归档和授权策略交给加载器，接着检查加载结果和 World 就绪状态。每次更新和每个目标平台都要单独审过。

## 归档审批

`TrustedPackageSha256` 是允许的整包摘要白名单，`PinnedArchives` 则把单个 Mod ID 固定到确切摘要。通用白名单检查先跑；只要包里含 Cooked 内容，就算只声明了数据资产也会触发 Cooked 检查。详见[准入实现](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Private/ModPackageArchive.cpp)。

| `bEnforcePackageAllowlist` | 纯 WASM | Cooked 资产、蓝图或混合包 |
| --- | --- | --- |
| 未设置，名单为空 | 无需摘要审批 | 需要精确归档固定 |
| 未设置，名单非空 | 必须在名单内 | 必须在名单内 |
| `True` | 必须在名单内 | 即使已固定也必须在名单内 |
| `False` | 无通用摘要要求 | 名单内摘要或精确归档固定 |

其他选包和兼容性检查依然照常生效，版本号固定也不能代替 Cooked 归档审批。遇到 `Untrusted` 也有可能是缺必需权限，改配置前先看 `FLoadResult::Detail`。

## 谁授予权限

- `APIPermissions` 只是给导出声明注册权限名，Mod 清单里的 `requiredGrants` 只是列出前置条件，两者本身都不会授出任何权限。敏感决策和业务校验必须留在游戏代码里；只读视图只能防止通过该绑定修改状态。
- 加载时，如果 `FLoadPolicy::Grants` 留空，默认放行所有已公开能力；一旦里面填了条目，没列出来的 Mod 就会拿到空权限集，而显式映射到空集合的 Mod 只能调用不需要权限的操作。缺必需权限或服务提供权限可能导致整个归档被拒。
- `StartExtensionSession` 可以按 Mod 覆盖准入时的限制，未列出的 ID 继续沿用加载策略；首次显式调用 `Prepare` 打开会话时，也可以传入 `FWorldPolicy::Grants`，后续 World 会复用同一会话。注意让覆盖策略与准入决策保持一致。详见[会话选择](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModEnv/Private/ModGameInstanceSession.cpp)。
- 举个例子：想禁止某个 Mod 调用任何带权限的操作，把它的规范 ID 映射到空集合即可；想放开 `ScoreWrite`，就把这个名字加进对应 ID 的集合并确保 API 声明要求了该权限，同时玩法代码里依然要校验改分请求是否合法。

## 执行边界

**WASM** 跑在 Wasmtime 的 Pulley 解释器里，受非共享线性内存、单次传输上限、燃料和调用额度约束。宿主只暴露 `umf.v1.invoke` 和 `umf.v1.next`，每次调用都校验调用方、回调帧和操作，不提供通用的 WASI 文件、进程或网络接口。即便如此，也要审查自己开放出去的宿主操作有没有间接越权、过重计算或副作用——WASM 触发陷阱后，已经提交的玩法改动是滚不回去的。

**蓝图和资产**直接由 UE 执行或加载。蓝图里能调到的引擎函数库、加载资产时的对象构造、畸形内容或高开销资源处理都不在 WASM 沙箱管辖之内，只能靠限制来源与资产类型、审查确切归档以及验收 Cooked 后端来控制风险。混合包同时承担两类风险。

联机场景要核对获准的玩法身份并要求客户端确认就绪计划，鉴权、权威判定、网络同步和存档校验全部留在游戏侧。对外分享日志前，记得把凭据、私有下载链接和个人信息抹掉。
