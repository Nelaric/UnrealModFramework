<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Design.md) | 简体中文

# 框架设计

UnrealModFramework 为 Unreal Engine 游戏补上了一层显式 Mod 机制：框架管导出、制作、包准入和扩展调度，游戏则决定允许 Mod 改什么以及什么时候生效。常见需求优先靠统一约定覆盖，约定表达不了的策略再通过游戏侧配置补充。任意拦截游戏函数，或靠文件路径优先级覆盖玩法资产，都不在框架的职责范围内。

[文档首页](README.zh-CN.md) · [术语表](Glossary.zh-CN.md) · [安全](Security.zh-CN.md) · [框架开发](Development.zh-CN.md)

[组件](#组件与公共边界) · [生命周期](#准备-world-并管理生命周期) · [分发](#分发-hook-与-event) · [内容](#决议内容服务与-world-patch) · [执行](#程序准入与混合调度) · [联机与存档](#多人准入与存档恢复)

```mermaid
flowchart LR
  Game[游戏导出] --> Tool[UHT 与 ModTool]
  Tool --> Host[游戏绑定]
  Tool --> SDK[作者 SDK]
  SDK --> Project[Mod 工程] --> Archive[.mod]
  Archive --> Loader[ModLoader]
  Loader --> Env[ModEnv]
  Env --> BP[ModBP]
  Env --> WASM[ModWASM]
  Env -. 可选 .-> Lua[ModLua]
  Env --> API[ModAPI] --> Host
```

## 组件与公共边界

| 组件 | 职责 |
| --- | --- |
| ModFramework | `ModLoader` 管归档解析与挂载；`ModEnv` 统一管会话、World 计划、执行器和回调顺序；`ModWASM` 和 `ModBP` 分别执行两类 SDK 实现；`ModAPI` 负责游戏导出、对象绑定和调用授权；`ExportMetadata` 定义导出契约，`HAL` 提供目录变更通知。 |
| [ModExtensions_Convenience](../UnrealPlugins/ModExtensions_Convenience/README.zh-CN.md)（可选） | 游戏侧运行时模块 `ModConvenience` 负责资产与对象绑定、锚点、数据、服务、存档和联机检查。核心插件和 SDK 生成器均不依赖该模块。 |
| ModExtensions_Distribution（可选） | `ModDistribution` 管账号会话、平台注册和 HTTP 访问，Steam、mod.io、Nexus 放在各自模块里；`ModManagement` 负责安装、导入、更新、配置方案和联机补齐；`ModPublishing` 负责在线发布，`ModDistributionEditor` 注册独立设置页。 |
| ModExtensions_Lua（可选） | 提供 Lua 执行器，收集脚本并为游戏 SDK 生成 LuaLS 声明。 |
| 宿主 Editor 与工具 | `BlueprintIntegration` 提供蓝图导出界面，`ExportCodeGenerator` 提供已保存元数据，`ModFrameworkEditor` 调起 ModTool。ModTool 的 `header`、`source`、`build`、`sdk` 四个命令组分别处理声明解析、Hook 源码变换、宿主构建校验和 SDK 生成。 |
| 游戏 SDK | 宿主与作者两个变体共享同一套契约身份。`GameExport` 提供 UE 侧投影，单独的 wasm32 投影提供客体头文件和注册元数据。 |
| `DevelopmentEditor` | 负责作者工程内的打包流程。工具栏导出的合并插件直接自带该模块，版本化发行包则以独立的 `ModDevelopmentSDKEditor` 插件交付。 |
| 本地打包 | 按执行器收集程序文件，按 SDK 固定的方式打包 UE 资产。生成的 `.mod` 可以同时包含 WASM、Lua 和蓝图。 |

发行扩展单向依赖核心插件。没装扩展时，`ModLoader` 走自己的启动扫描和目录监听配置；装了扩展后，它通过 `StartupPackageSource()` 把选中的路径和加载策略交给 `ModLoader`，但不会覆盖游戏已经绑定的启动来源。即便它返回空列表，也会替代本地扫描，避免重复扫一遍目录。

游戏依赖 `ModFramework`，同时把游戏特有的逻辑和私有类型留在游戏里，导出代码随所属模块一起编译。运行时模块只依赖 Runtime 兼容组件；作者侧只跟公开 SDK 和版本化协议打交道，不需要接触游戏源码。

投影、受支持的签名、所有权和宿主连接都在构建期敲定，有歧义或不受支持的导出直接在编译阶段拦下；运行时则对照已发布的契约校验存活对象、作用域和授权，同时保留 UE 反射与蓝图覆写语义。已发布的模块名、`/Script` 身份、Mod ID 和包根要保持稳定（需要改动时显式迁移），配套 SDK 要作为一个整体交付，调整打包或内容后端时也不能破坏既有声明和回调的兼容性。

### SDK 生成

```mermaid
sequenceDiagram
    participant E as 游戏编辑器
    participant T as ModTool
    participant U as UBT / UHT
    participant A as 作者 SDK
    E->>T: build-author-sdk
    T->>U: 准备目标契约
    U-->>T: 声明与生成产物
    T->>T: 校验输入并建立快照
    T->>U: 构建作者插件
    U-->>T: 编辑器二进制文件
    T->>A: 发布资源与 Manifest.json
    T-->>E: AuthorResult.json
```

工具栏负责组装作者插件，版本化发行包还会另外产出一份宿主变体。链接校验能证明构建身份一致，但不能代替在真实运行游戏里测回调表现。见[SDK 与发行产物](Reference/Tools.zh-CN.md)。

Editor 会基于校验通过的公开产物快照，直接在 `Saved/ModTools/DevelopmentSDK/<平台>/<插件名>` 下构建游戏 SDK。只有编译、契约、ABI 以及最后一次取消检查全部通过后，才会原子写入 `Manifest.json`。如果重编失败，工具会在原目录把上一版 SDK 文件还原回去；进程中途被杀掉时，下次构建也会自动完成恢复。

生成的游戏 SDK 定义了某个具体游戏发行版的 ID、类型、签名和能力，框架 API 参考则说明宿主侧的公开接入入口。见[API 参考](API/README.zh-CN.md)。

## 准备 World 并管理生命周期

```mermaid
stateDiagram-v2
    [*] --> New
    New --> Preparing: Prepare
    Preparing --> Ready: 发布计划
    Preparing --> Draining: 失败或 Stop
    Ready --> Draining: 失败或 Stop
    New --> Draining: Stop
    Draining --> Closed: 分发排空
    Closed --> [*]
```

上图描述的是 **World** 的状态流转。归档挂载属于进程级资源，每个 GameInstance 各自维护一个会话。清理完成后失败详情依然可读；如果就绪通知本身出错，已经发布的计划也会转入排空状态。

| 生命周期 | 所有权 |
| --- | --- |
| 进程 | 持有已准入归档和挂载身份。同一个 Mod ID 或 Cooked 包根同一时刻只允许一个已挂载版本；同一进程里的 PIE 会话共享挂载。 |
| GameInstance 会话 | 持有所选包集合、权限限制和持久化 Mod 实例。准入完成且宿主初始化后触发加载回调，各 World 借用该会话直到回调排空。 |
| World | 持有运行计划、回调、内容决议、服务和 Patch 效果；每个 World 的就绪状态、授权和句柄各自独立。 |
| 本地玩家或对象 | 玩家绑定跟着本地玩家和所属 World 走；对象绑定在所属作用域和目标对象有效期内可用；其余玩家策略归游戏管。 |

单机默认路径下，只要 World 是新建的、GameInstance 存在且开启了自动准备，`OnWorldBeginPlay` 就会调用 `Prepare`；`OnWorldTickStart` 负责检查就绪服务并派发排队 Event。联机或自定义准入流程则需要手动调 `Prepare`，并提前注册核心内容槽、初始提供者和必需锚点。可选插件的[运行时绑定](GameDeveloperGuide.zh-CN.md#运行时绑定)也能在 World 就绪后建立。

1. 选好包并开启或复用 GameInstance 会话。依赖项排在消费方之前，满足依赖的候选按偏好顺序排，同级用稳定 ID 决出先后；缺必需依赖、存在冲突或环路都会直接拒掉整个计划。
2. 打开 API 作用域、装入定义、核对契约并跑 `ValidatePreparation`；完成内容决议、规划 Patch 并执行 `StageSavedState`，然后再实例化并注册 World 实现。
3. 校验服务提供声明、生成回调快照、应用符合条件的 Patch、校验服务并绑定消费方；比对预期玩法摘要、发布计划，再向声明了 `OnModWorldReady` 的生命周期实现发送通知。放行玩法前务必确认最终状态。

所有玩法 API 调用、扩展操作和回调都必须在 Game Thread 上跑。提供者对象由游戏自己管生命周期，在还需要对外服务期间保持注册有效；授权撤销、对象销毁或作用域清理都会让访问失效，切 World 或换玩家上下文后需要重新拿绑定。

World 关闭时会停掉新调用、排空在途分发，并清掉框架持有的效果与绑定（玩法层产生的副作用由游戏自行回滚）。即将卸载的 Mod 会在资源还处于挂载状态时收到卸载前通知，趁这时把持有的引用放干净——残留租约或 UE 引用会拖慢卸载。想改包集合就开新会话，碰到进程级挂载身份冲突则需重启进程。

## 调用导出 API

```mermaid
sequenceDiagram
    participant G as 游戏
    participant E as ModEnv
    participant W as ModWASM
    participant A as ModAPI
    G->>E: ChangeScore 已提交
    E->>W: Hook_PostChangeScore
    W->>E: 调用 GetScore
    E->>A: 检查作用域与绑定
    A->>G: GetScore
    G-->>A: 分数
    A-->>E: 投影结果
    E-->>W: 响应字节
    W-->>E: 回调结束
    E-->>G: Post 结束
```

这是[首次接入](GettingStarted/GameDeveloper.zh-CN.md)里那条完整调用链：引擎 Actor 始终留在游戏进程里，WASM 客体只在当前回调帧内拿到源对象的受限绑定。

API 把显式提供者的能力暴露给 Mod，生成的调用都在 Game Thread 同步执行。World API 作用在已注册的存活对象或当前回调的获准源对象上；Player 示例则走本地玩家子系统。蓝图实例导出接受标量输入以及标量或空返回值，C++ 导出还可以收发 SDK 定义的公开对象投影。

每次调用都要符合作用域、签名、类型和权限限制。绑定默认只开放已发布视图，宿主导出也可以显式打开范围更大的 `FullView`。拿到输出前先确认调用成功：线程不对、权限被拒、对象已失效、绑定过期或签名不匹配都会报错。业务层面的失败通过 API 自己的参数和返回值表达；注意调用报错前可能已经触发了部分副作用。

只有在签名和策略保持兼容时才能沿用旧名字。一旦签名、投影、所有权、权限、线程要求或行为语义出现破坏性变化，就必须升契约主版本、换新 ID 或补兼容适配层，同时重建宿主和 SDK，并把 Cook、联机和存档兼容性分别验一遍。

## 分发 Hook 与 Event

**Hook** 挂在真实游戏操作上，没有覆写时照常跑原逻辑；**Event** 则是游戏显式发出的事件通知。两者都只在当前 World 生效。在客户端上，仅限权威端的 Hook 会直接跑原逻辑而不触发 Mod 回调，仅限权威端的 Event 则直接拒掉发布。Mod 想主动发 Event，前提是该 Event 声明了发布权限，且自定义授权策略还可能进一步限制允许发布它的 Mod。

| Hook 阶段 | 保证与要求 |
| --- | --- |
| `Pre` | 观察输入；启用对应操作并在权限允许范围内时，可以改输入或带合法结果取消本次调用（取消后会跳过 `On` 和 `Post`）。 |
| `On` | 执行原操作或获准的替换实现；每个获准的包装者在本次回调里必须调用续调恰好一次。 |
| `Post` | 观察成功结果；要改返回值必须显式开放该操作且具备权限。因为失败也可能发生在核心操作提交之后，务必同时看状态和提交标记。 |

C++ 自动 Hook 默认全开三个阶段，可按需放行改输入、取消和替换，宿主也可以逐阶段关掉；蓝图 Hook 默认只开放 `Post` 观察。不支持的操作或载荷组合过不了校验，同一源对象在同一通道重入 Hook 会被直接拒绝。每次分发都基于固定的订阅快照：同一阶段里先满足显式的前后顺序约束，再按优先级升序排，最后用稳定的 Mod ID 和处理器 ID 兜底；出现环路或互相竞争的替换实现时校验失败。

`Immediate` Event 同步投递；`NextTick` Event 入队等到 World Tick 再发，队列满了直接报错。发事件需要 World 已就绪且事件源存活；如果源或载荷失效、或者 World 关闭，排队里的事件可能被丢弃。投递顺序是确定的。退订默认在本轮分发结束后生效，配了即时退订策略则能在当前分发中直接跳过已移除的监听者。单个监听者出错只会上报，不会打断其他有效监听者；同一通道禁止递归发布。

扩展支持受支持的标量、反射值投影和 World 对象投影。值投影开放声明好的字段；对象视图只读，回调一返回就失效。具体支持哪些载荷与操作组合，以生成 SDK 为准。

### 蓝图行为类

ModTool 在 `GameExport` 里保留了以 `UModBehavior` 为根的 SDK 行为继承树。每个参与注册的 Mod 类都必须直接继承一个公开的 SDK 父类；同一个 Mod 可以在同一个父类下写多个并列的 C++ 类和蓝图类，各自拥有独立身份、状态和注册项。这条约束只管参与注册的扩展类，Mod 内部辅助类和私有变量不受影响。

蓝图沿用 UE 常规编译、Cook 和反射入口 `ExecuteX()`，加载时由游戏核对真实直接父类是否在 SDK 目录里。成员调用会自动借用当前回调源对象或宿主签发的绑定，绑在对象上的委托只监听对应源对象，**Next Mod Hook** 则拿原始输入继续跑当前 `On` 包装。从游戏蓝图投影继承来的回调也只会对兼容源对象生效。

## 决议内容、服务与 World Patch

核心计划在准备 World 时处理 `Extensions.json` 中的声明。

- **内容**：游戏定义内容槽、逻辑 ID、接受的资产类和允许的操作，Mod 可以提供、替换或禁用条目。有合法的显式胜出者时优先用它，否则优先级最高的胜出，原版资产兜底；最高优先级里出现多个 Mod 并列则决议失败，而禁用项胜出会屏蔽该条目。游戏在实际要用到资源的地方做决议，加载后按 UE 正常所有权管理。
- **服务**：World 服务按声明的提供者、类型、签名、版本范围和授权匹配。提供方在 **On Mod Register** 里注册（或挂在配好的 Patch Actor 上），消费方在 **On Mod Bind** 里拿类型化绑定。必需服务缺席、有歧义或不兼容都会让 World 准备失败；所有者、目标对象或 World 一失效，绑定就会过期。
- **World Patch**：Patch 需要游戏预先定义锚点并授予权限，用来生成 Actor、在许可位置挂场景组件或注册 Cooked 数据资产。规划阶段会检查冲突、依赖和服务要求，Actor 和组件类效果只在权威端跑。必需效果不可用会导致准备失败；配置了等待条件的合规可选 Patch 可以等锚点出现后再应用。World 关闭时会把框架持有的效果全部清掉。

计划准备失败时，不要放行玩法。碰到包或依赖被拒、缺授权或计划无效，修正输入或策略后按情况重新准备会话或 World；游戏层已经落地的副作用仍需游戏自己补偿。

### ModConvenience 的动态绑定

World 就绪后，插件为该 World 选中的包建立索引，只收录路径符合 `UMF/` 约定且在 `requiredGrants` 中声明了对应权限的资产。游戏可以在就绪前后绑定成员或组件。对象销毁或关卡卸载时释放关联效果。增减绑定不会改变会话已选中的包集合。

同名核心内容槽已有决议时，优先采用核心结果，包括禁用条目。按目录查找的内容槽以最小的 `LoadRank` 为优先。该名次并列或胜出资产不可用时，保留游戏默认值。插件的联机清单按固定顺序汇总资源目录，双方即使按不同顺序生成 Actor，也能比较同一份目录。


## 程序准入与混合调度

```mermaid
flowchart TD
  D[发现或显式输入] --> I[解析并匹配游戏与目标]
  I --> H[校验载荷摘要并计算整包 SHA-256]
  H --> C[校验选择、授权和契约]
  C --> A{资产模式}
  A -->|固定目标| M[校验后端并挂载]
  A -->|跨平台| B[构建或复用本机原生包]
  B --> M
  A -->|无资产| P[已准入包]
  M --> P
  P --> S[固定会话并准备执行器]
  S --> W[准备 World]
```

UMF 默认开放社区归档，游戏可以在加载前自行筛选输入。逐 Mod 授权和 WASM 沙箱分别控制执行时的能力与隔离范围，详见[信任与权限](Security.zh-CN.md)。打包资产时，作者工程的 `/Game/` 路径会被迁到名为 `Mod_<guid>` 的临时插件里，加载器先校验命名空间、容器和资产注册表，通过后才交给玩法。见[资产身份](../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#资产与身份)。

玩家从哪下、怎么导入、什么时候启用 Mod，全由游戏决定。下载完成后，游戏把本地文件路径、只读字节切片或可定位输入流交给 `ModLoader`，三种输入走同一套解析、完整性校验、兼容性检查和加载策略。下载逻辑完全跑在游戏侧，Mod 导入表里拿不到任何网络或文件系统权限。

纯程序包省略 `target`，索引包含 `manifestSha256` 和 `programs` 数组。每个文件都归属于指定执行器。例如，`Wasm` 使用 `Main.wasm` 和 `Program.json`，`Lua` 使用相对于 `Scripts/Lua/` 的源码路径。固定目标 Cook 在清单里声明单个 `target`，并在索引的 `entries` 中列出容器文件。

游戏开发者生成 SDK 前可以在 **项目设置 → Mod Framework → 实验性** 勾选 **启用跨平台 Mod**，默认关闭。开启后，SDK 把宿主内容契约绑定到作者工具。含资产的归档在清单的 `portableContent` 中记录版本和契约摘要，该字段与 `target` 互斥。索引的 `entries` 依次描述程序文件之后的两段数据，`Content/SourceContent.bin` 保存迁移后的完整源资产，`Content/PortableContent.bin` 保存可重定位的包和资源数据。

游戏核对契约后，按实际渲染环境生成资源、原生包和注册表。缓存按资源、包、容器分层保存在本机。启动时等待资产准备完成再固定 Mod 会话。准备失败会阻止整包启用，包括所有程序。作者无法通过打包请求切换这项能力。

[UMFMOD v1](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModPackageFormat.h) 用持久 GUID 标识 Mod，只读清单检查和正式加载共用同一个解析器。只读检查只算摘要、读元数据，不挂载容器、不写缓存、也不起执行器。游戏可以通过 `ModManagement` 选已装版本，也可以自己喂包数据。

同一 Mod 的多个兼容归档若具有相同的 GUID 和版本号，加载器只选第一个符合条件的归档。若游戏锁定了具体文件，加载器会先按 SHA-256 筛选。

### ModEnv 与执行器

`ModEnv` 在启动时挂上加载器的准入回调和游戏桥接。每个 GameInstance 会先锁定选中的包，再给每个带可执行代码的 Mod 建独立环境。宿主逐个核对实现的 SDK 父类、作用域、通道、签名、阶段和授权，执行器再把真实入口跟准入清单对齐。缺执行器或者任意实现激活失败，整个计划都会被拒，并在包仍被锁定时逆序清理已经激活的作用域。

| 调用阶段 | 所属模块与职责 |
| --- | --- |
| 加载与准入 | `ModLoader` 校验归档。`ModEnv` 核对公开契约，按执行器分组实现和文件，在挂载前调用各执行器注册的校验函数。 |
| 会话与派发 | `ModEnv` 持有 GameInstance 会话、World 实例和服务注册，安排回调顺序并管事件订阅、嵌套调用与清理。 |
| WASM 接入 | `ModWASM` 管 Wasmtime 引擎、Pulley 配置、线性内存、导入桥接和字节协议，把返回的动作字节译成继续、替换或取消，并单独回传投影值。 |
| Lua 接入 | 可选的 `ModLua` 模块在挂载前校验 UTF-8 文件和入口，会话启动时为每个 Mod 在当前 GameInstance 中建立独立解释器环境。 |
| 蓝图接入 | `ModBP` 解析 SDK 父类、创建蓝图接收对象并通过 UE 调已注册回调，同时通过执行器接口向宿主暴露当前接收者和续调句柄。 |
| 游戏访问 | `ModEnv` 验当前实例和作用域，`ModAPI` 验导出签名、对象绑定、权限和可变性；服务调用通过 `IServiceScope` 进出宿主派发作用域。 |

各执行器向 `ModEnv` 注册工厂。[执行器注册表](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModEnv/Private/ModExecutorRegistry.cpp)按 `executorId` 对类和文件分组，并确认每个必需的执行器都已就位。`ModAPI` 独立负责调用授权。

每个实现由 `(ModId, ClassId)` 唯一标识：每个会话为每个生命周期类建一个持久实例，每个 World 为每个行为类建一个独立实例。各执行器共用同一套游戏通道——比如两个 WASM 类和两个蓝图类都订阅了同一个 Event，事件一发就会到达全部四个接收者，没订阅的类不会收到。显式顺序、优先级和稳定注册键跨语言通用。每个 `On` 包装帧只持有一个一次性续调句柄，下游操作一旦跑过了，就算包装层后面报错也不会重放。

游戏只暴露函数和回调，载荷里只有签名约定的值和不透明句柄。宿主每次调用都会核对当前源对象、调用方、对象类型、World、玩家和只读限制，包声明无法给自己提权。借用引用随回调帧过期，World 引用切图即撤销，嵌套调用返回时会恢复外层帧。

Windows、macOS、Linux、iOS 和 Android 宿主跑的是同一条 WASM 执行路径：作者发标准 wasm32 代码，游戏按目标架构静态链接 Wasmtime。`ModWASM` 把编译目标写死为 `pulley64`，由 Cranelift 编成 Pulley 字节码再交给 Pulley 解释执行。如果引擎没法启用 Pulley，准备阶段直接报错，绝不回退到原生 JIT、包内预编译代码或第三方动态库，整个执行过程全程受燃料、栈、内存和调用上限约束。

[ModWasmProtocol.h](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModWASM/Public/ModWasmProtocol.h) 定义了 v1 传输协议。客体只导入 `umf.v1.invoke` 和 `umf.v1.next`；帧使用小端偏移和长度、不透明 64 位实例 ID，单次传输含帧开销上限 1 MiB。宿主会校验模块结构与操作表，非共享 wasm32 线性内存上限为 1024 页（64 MiB）。评估 ABI 变更时要一并考虑这些实现上限。

旧版原生 Mod 包需要重编，以前嵌套继承的扩展类要改成直接继承 SDK 父类。蓝图依然直接跑在 UE 里，限制生成接口并不能隔离所有引擎入口、Cooked 资产加载或资源开销，这些风险还是得靠游戏自己的包准入策略来兜底。

Mod 自有类描述用成员指针直接绑定原始 C++ 字段和方法，每个反射属性只存一份。归档编解码器遍历已声明的 Mod 字段、跳过临时值，按稳定字段名读写标量和 UTF-8 字符串。Mod 强弱引用只在本地生命周期内生效，循环收集器会顺着反射强引用遍历。游戏对象查询解析 SDK 描述符和策略放行的句柄，获准的游戏对象可以通过单独的宿主租约保活，直到主动释放或 World 关闭。

注册、服务绑定和玩法计划发布全部完成后，World 才算就绪。关闭时先停掉新调用、排空在途分发、撤销订阅和句柄，再销毁 World 实例；等全部 World 都排空了再结束 GameInstance 会话，最后释放包租约。

## 多人准入与存档恢复

多人联机在 Game Thread 上完成握手。登录时服务端比对游戏基础版本、发行元数据中的 `baseRegistrySha256`、生成契约以及按加载顺序排列的 Mod GUID。每个 Mod 只按 GUID 识别，版本号和归档摘要不参与身份比较。客户端随后核对地图和完整的 World 玩法计划，准备就绪后发回确认，服务端收到确认才放行 Join。身份认证、网络同步、切图、重连和其他准入规则仍由游戏负责。

读档时按 GUID 匹配已安装的 Mod，同一 GUID 的版本变化不会单独阻止读档。游戏存档策略负责校验基础发行版和导出契约、校验或重写引用，并按数据块版本逐步迁移。应用 World 效果前先检查必需 Mod 和数据兼容性。缺少可选 Mod 时可以保留其数据块。迁移在副本上执行，通过校验后再写进新槽位。

## 未来设计与发行验收

跨进程预览还需要版本化传输协议和 Cooked 资产移交方案。目前对通用预览、更宽泛的类型投影、工作线程调玩法接口、动态 UE 反射或 Global Shader 注册以及原生热替换都没有兼容性承诺。未来即使做 Global 服务，作用域也仍限于 GameInstance；跨图保留服务端玩家绑定则需要在目标 World 里按稳定身份和可序列化状态重建。

凡是宣称支持的引擎构建、游戏版本、架构、构建配置、内容后端和渲染环境，都要在真实打包游戏里逐一验收——覆盖挂载、资产发现与加载、材质渲染和退出清理，用到 WASM/蓝图回调、多人联机或存档时也要分别测通。
