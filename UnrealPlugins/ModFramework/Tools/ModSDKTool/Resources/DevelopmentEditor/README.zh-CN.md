<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# Mod 作者指南

本指南可直接在游戏 SDK 中使用。游戏方负责提供匹配的游戏构建、编辑器构建、公开操作、下载渠道和安装规则。ScoreEcho 示例中的名称均为教学约定，实际开发请以**手中的 SDK** 为准。

[准备](#安装游戏-sdk) · [第一个 Mod](#第一个-mod) · [蓝图](#创建-mod-行为蓝图) · [WASM](#wasm) · [声明](#声明并绑定扩展) · [安装](#安装与分发) · [诊断](#诊断) · [自动化](#无界面打包)

## 安装游戏 SDK

1. 按发行方要求匹配游戏版本、UE Editor **BuildId**、操作系统及架构。需要 Cook 资产时，安装对应的 UE 平台组件和平台 SDK。iOS/iPadOS 使用 Mac。
2. 每个 Mod 使用一个独立的 UE 工程。本例选择**游戏 → 空白 → 蓝图**，命名为 `ScoreEcho`，不添加初学者内容，关闭编辑器。工程名以 ASCII 字母开头，后面最多接 63 个 ASCII 字母、数字或下划线。避免与已安装插件重名。
3. 将收到的插件目录复制到 `.uproject` 同级的 `Plugins/`。若发行包有 `Plugins/` 目录，一并复制里面的全部插件。在**编辑 → 插件**中启用，重启后在关卡编辑器工具栏查找 **打包Mod**。编译器、库和资源应随提供 `DevelopmentEditor` 的插件存放。

~~~text
ScoreEcho/
  ScoreEcho.uproject
  Config/DefaultGame.ini
  Plugins/
  Content/
  Source/ScoreEcho/Public/
  Extensions.json
  Saved/PackagedMods/
~~~

`Source/` 放代码，`Content/` 放资产，`Extensions.json` 放额外声明，按需创建即可。打包器将 GUID 写入配置文件并创建输出目录。作者 SDK 与游戏宿主插件分开使用。

| 作者提供 | SDK 执行 |
| --- | --- |
| 蓝图或其他 UE 内容 | 为一个目标 Cook，无需调用 WASM 编译器。 |
| 仅 SDK C++ | 编译成 Mod 内各类共用的一个 wasm32 程序，跳过 Cook。 |
| 二者混合 | 两种载荷写入同一个特定目标归档。 |

## 第一个 Mod

如果游戏开放了计分板的 `ChangeScore` Post Hook 和 `GetScore()` API，可创建以下 `Source/ScoreEcho/Public/ScoreEchoBehavior.h`。这条路线需要游戏提供 WASM 制作工具。仅有蓝图 SDK 时可按下一节操作。

~~~cpp
#pragma once
#include "ScoreBoard.h"
#include "ScoreEchoBehavior.generated.h"

UCLASS()
class UScoreEchoBehavior : public UScoreBoardModBehavior
{
    GENERATED_BODY()

public:
    void Hook_PostChangeScore() override
    {
        UE_LOG(LogTemp, Log, TEXT("ScoreEcho score=%d"), GetScore());
    }
};
~~~

保持 `Content/` 为空，点击 **打包Mod**，按下文说明安装 `Saved/PackagedMods/` 下的文件。在游戏中触发改分，查找游戏日志中的 `ScoreEcho score=` 和新分数。若游戏没有该 Hook，请使用 `ModWasmTypes.json` 列出的回调。下文的生命周期类不依赖游戏 Actor 即可输出日志。

### 选择扩展父类

GameInstance 生命周期类直接继承 **Mod Instance**（`UModInstance`），World 行为类直接继承 SDK 发布的行为父类。SDK 自身保留继承链。同一个 Mod 内，多个 C++ 类和多个蓝图类可以共用同一个 SDK 父类，各有独立实例和回调注册。例如，C++ 计数器和蓝图显示组件可以同时响应同一事件。两种语言沿用统一的 Hook 和 Event 顺序。

Mod 扩展类之间不能继续派生，蓝图也不能继承 Mod 自定义 C++ 扩展类。通用逻辑可放在普通辅助类中。游戏访问限于已发布的函数及宿主提供的对象。游戏对象属性不导出，Mod 自有变量、显式值参数和事件载荷仍然保留。

## 创建 Mod 行为蓝图

生成的 `GameExport` 模块在 `Source/GameExport/Public/` 下提供反射行为父类，游戏须包含匹配的宿主定义。本例中游戏 Actor `AScoreBoard` 对应 `ScoreBoard.h`、`UScoreBoardModBehavior` 及选择器中的 **ScoreBoard Mod Behavior**。若发布的是名为 `BP_ScoreBoard` 的蓝图投影，对应 `BP_ScoreBoard.h` 和 `UBP_ScoreBoardModBehavior`。

1. 在**内容浏览器 → 蓝图类 → 所有类**中选择 **ScoreBoard Mod Behavior**，将具体蓝图类保存到工程 `Content/`。
2. 选择**我的蓝图 → 函数 → 覆写 → Hook_PostChangeScore**。在 **Self** 上搜索并调用继承的 `GetScore` 成员。成功时把结果传给开发版游戏的 **Print String**，单独处理 **Failed** 分支。编译并保存。
3. 为游戏的目标平台打包。安装前请游戏方批准归档摘要。触发相同的玩法操作。若同时保留两种示例，各自会作为独立监听者运行。

生成的覆写自动注册 ID 和签名，`ExecuteHook_PostChangeScore()` 负责派发。回调没有载荷引脚。在同步分发期间，成员 API 使用当前源对象。先处理调用失败，再解释业务结果。On **包装**回调须在分发期间调用一次且仅一次 **Next Mod Hook**。观察回调无需续调。

回调外可用已授权的别名、提供者、服务或返回的对象。借用绑定在回调结束时失效。使用 World 绑定的 `BindEvent_*()` 订阅指定来源，通过返回的令牌调用 `UnbindEvent()` 退订。委托接收者可为 Mod 实例、行为或其拥有的对象。旧图表需用成员调用替换源对象获取节点和静态调用节点，重新编译。

## WASM

将 C++20 Mod 行为写在独立工程的 `Source/<模块>/` 下，包含游戏 SDK 的行为头文件。`.generated.h` 应排在其他头文件之后。SDK 收集源单元并生成注册代码和各实现的创建入口。打包器将它们共同编译到 wasm32 目标。宿主对每个回调校验通道、签名、阶段和授权。

支持 C++ 的作者 SDK 包含 `Native/Include/SDK/Public/` 下的 `GameNativeSDK.h`、`ModWasmABI.h`、`ModWasmTypes.json`，以及 `Resources/Toolchains/Wasm/` 下匹配作者主机的编译工具。发行方组装时可以通过 `WASI_SDK_PATH` 指定解压好的兼容工具链，否则发行工具使用固定的 WASI SDK 33 归档。Mod 作者直接使用随包分发的 Clang、wasm-ld、头文件和静态运行库。

使用保留 RTTI、关闭 C++ 异常的单线程 C++20 子集。模块使用 SDK 生成的显式初始化与导出入口。宿主不提供 WASI 系统环境。避免依赖文件系统、网络、线程或原生 UE 库。若链接时出现不支持的导入或未定义符号，应移除对应依赖，或改用已发布的游戏函数。

将以下生命周期类保存为 `Source/ScoreEcho/Public/Instances/ScoreEcho.h`。GameInstance 实例激活后执行一次 `OnModLoadCompleted()`，可以在其中初始化 Mod 状态或写日志。`OnModWorldReady()` 和 `OnModWorldClosing()` 使用各自的 World 绑定。依赖 Actor 的操作可以在相应的玩法 Hook 中执行。所有 World 排空后调用 `OnModBeforeUnload()`。

```cpp
#pragma once
#include "ModInstance.h"
#include "ScoreEcho.generated.h"

UCLASS()
class UScoreEcho : public UModInstance
{
    GENERATED_BODY()

public:
    void OnModLoadCompleted() override { UE_LOG(LogTemp, Log, TEXT("Mod loaded")); }
    void OnModWorldReady() override { UE_LOG(LogTemp, Log, TEXT("World ready")); }
    void OnModBeforeUnload() override { UE_LOG(LogTemp, Log, TEXT("Mod closing")); }
};
```

SDK 会收集 `Source/<模块>/` 下包含 SDK 头文件的文件及其关联源码。客体代码避免直接包含 `Engine/`、`GameFramework/`、`UObject/` 或 `Modules/` 下的头文件，扫描器会跳过这些源文件。兼容头 `CoreMinimal.h` 提供 SDK 类型。反射需要与文件名一致且放在最后的 `.generated.h`，类须在全局作用域，只有一个公开基类。

`GameNativeSDK.h` 提供行为接口的 WASM 实现。本例中 `UScoreBoardModBehavior` 是 SDK 中 `AScoreBoard` 表示类型的别名。成员调用返回声明的值或 `void`，宿主拒绝或响应无效可导致回调陷阱。只调用当前接收者获准使用的函数。SDK 字符串使用 UTF-8，文本写入拒绝内嵌空字符及超过 4096 字节的字符串。

只使用公开的阶段。`Hook_PreChangeScore` 与 `Hook_OnChangeScore` 仅在启用时存在。On 覆写默认采用 Wrap，须调用一次 `Next()`。可用 `static constexpr Mod::Native::FExtensionOptions ConfigureExtension(FStringView Id, uint32 Stage)` 指定操作、优先级和顺序，宿主逐项校验。若游戏发布 `ScoreChanged` Event，可覆写 `Event_ScoreChanged()`，或用 `Bind_Event_ScoreChanged<&UReceiver::Method>(Receiver)` 绑定 World 内 Mod 自有对象并保存可移动的订阅句柄。

### Mod 数据与游戏对象

将以下 Mod 自有数据类保存为 `Source/ScoreEcho/Public/Data/PlayerData.h`。在 WASM 回调中通过 `Mod::Native::NewObject<UPlayerData>()` 创建实例。通过 `GetClass().FindProperty()` 或 `FindFunction()` 访问自己声明的成员。直接 C++ 操作和反射访问同一份字段数据。

```cpp
#pragma once
#include "UObject.h"
#include "PlayerData.generated.h"

UCLASS()
class UPlayerData : public UObject
{
    GENERATED_BODY()

public:
    UPROPERTY(SaveGame)
    int32 Score = 0;

    UPROPERTY(Transient)
    int32 RuntimeCounter = 0;

    UPROPERTY()
    FString PlayerName;

    UFUNCTION()
    void AddScore(int32 Value) { Score += Value; }
};
```

`UCLASS()` 声明拥有一个公开基类的全局作用域类。可以用 `UCLASS(Abstract)` 标记抽象辅助类。所有注册的扩展仍需直接继承获准的 SDK 父类。前端支持标记了反射的实例字段及无歧义实例方法。字段支持布尔值、定宽整数、浮点、UTF-8 `FString` 以及 Mod 对象的强引用和弱引用。反射函数接收受支持的值或常量引用，返回值或 `void`。这些宏与生成的成员属于独立 SDK 类型系统。

包含 `ModArchive.h` 后可使用 `Mod::Native::Serialize` 和 `Mod::Native::Deserialize`，对象创建与回收需包含 `ModNativeSDK.h`。默认仅序列化 `SaveGame` 字段。使用 `EModArchive::AllPersistent` 可同时保存其他可序列化字段。恢复数据时，`Transient` 字段保留当前值。归档存储已声明的标量和字符串值。运行时对象身份和订阅保留在 World 内。`Mod::Native::CollectModGarbage()` 可在活动 World 中回收由反射强引用形成的循环。

`Mod::Native::FindGameObject<T>(Alias)` 和 `Mod::Native::TGameClass<T>` 使用游戏提供的别名。`Mod::Native::TGameClass<T>` 可加载获准的蓝图类，并在游戏授予创建权限时构造实例。游戏视图提供对应的 SDK 描述。使用 `IsValid()` 校验借用的游戏视图，使用 `Mod::Native::TStrongGameObject<T>` 请求获准的强引用租约。在游戏线程的回调期间执行绑定到 World 的操作。

如果 SDK 发布了本地玩家提供者 API，用游戏为该提供者开放的别名构造 `FGamePlayer`，再调用生成的方法。调用会在当前 World 解析别名，并使用该玩家获准的作用域。

## 生命周期与授权

| 时机 | 适合的操作 |
| --- | --- |
| GameInstance 会话打开 | 在 `OnModLoadCompleted` 初始化持久状态。蓝图收到加载通知，WASM 覆写无参数。 |
| 每个 World | 在 `OnModRegister` 注册订阅和服务，在 `OnModBind` 获取服务。计划发布后，WASM 生命周期实现还可接收 `OnModWorldReady`。 |
| 换图或退出 | 在 `OnModWorldClosing` 释放 World 句柄，换图后重新获取绑定。会话结束时在 `OnModBeforeUnload` 释放其余引用。 |

公开函数仍可能要求权限、匹配的玩家、可写视图或权威端。清单用于声明需求，授权由游戏决定。请向发行方确认可用 ID、别名和可选依赖缺失时的处理方式。

## 声明并绑定扩展

用 **Register Mod Extension** 手动订阅回调，或为 Mod 声明依赖、服务、内容槽、补丁时，将声明保存到工程根目录的 `Extensions.json`。打包器自动读取该文件。将 `schemaVersion` 设为 3。发行 SDK 会补齐省略的签名，并拒绝不匹配的显式签名。打包器从各个 C++ 与蓝图实现收集自动回调声明。

| 清单条目 | 声明内容 |
| --- | --- |
| `contracts` | SDK 中的 Hook 或 Event `id`。若提供 `signature`，它须匹配 SDK 的 `signatureHash`。 |
| `dependencies` | 必需或可选的 `guid`。`minimum` 包含下界，`before` 不含上界，`required` 默认为 true。 |
| `services` | 服务 `id`、`provider` 中的提供者 Mod GUID 和 SDK 的 `typeId`。签名使用 `serviceSignature`。版本范围和必需标记与依赖项相同。 |
| `provides` | 声明提供的服务 `id`、`typeId` 和 `version`。可指定 `permission` 或作为提供者的 `patch`。 |
| `content` | 游戏定义的 `slot`、逻辑 `id` 和 `action`（`provide`、`replace` 或 `disable`）。提供或替换时，`asset` 须为 Mod 内的软对象路径。可选的 `priority` 参与内容槽决议。 |
| `patches` | Patch `id`、获准的 `anchor` 及一个效果。生成 Actor 使用 `actorClass`。`componentClass` 用于挂接组件，`dataId` 和 `dataAsset` 用于注册 Cooked 数据。`conflictKey` 和 `required` 指定冲突及失败策略，`after` 指定同锚点的顺序。可用 `requiresServices` 要求已声明服务，或为可选 Patch 的首个锚点设置大于 0 且不超过 3600 的 `waitSeconds`。 |
| `incompatible`、`requiredGrants` | 分别列出冲突的 `guid` 条目和游戏授权策略下的必需权限 `id` 条目。 |

在 **On Mod Register** 中，使用 **Register Mod Extension** 和 SDK 的回调类型绑定获授权的 Hook 或 Event 处理器。使用返回的凭证退订。观察者读取载荷，修改器返回匹配的值，取消处理器在获准时提供合法结果。World 对象投影只读，回调返回时失效。使用生成的投影节点读取它。

在 **On Mod Register** 中使用 **Provide Mod Service** 提供已声明的 World 服务，或声明兼容的 Patch Actor 作为提供者。消费者在 **On Mod Bind** 中使用 SDK 的 **Acquire Service** 节点获取匹配的类型化绑定。绑定只在该 World 使用。在 **On Mod Before Unload** 中释放玩法及资产引用。

例如，假设游戏定义了接受该资产类型的 `Badges` 槽位，另一个 Mod 提供可选功能，可参考下列声明。将示例 GUID 换成对方 Mod 的持久 GUID，不能与自己相同。该槽位使用 `Content.Badges` 权限。如果游戏限制了此 Mod 且未授予该权限，在 `requiredGrants` 声明它可使宿主提前拒绝。每个受支持的数组最多接受 256 个对象。

~~~json
{
  "schemaVersion": 3,
  "requiredGrants": [{ "id": "Content.Badges" }],
  "dependencies": [
    { "guid": "0123456789abcdef0123456789abcdef", "minimum": "1.0.0", "before": "2.0.0", "required": false }
  ],
  "content": [
    { "slot": "Badges", "id": "HighScore", "action": "provide", "asset": "/Game/UI/T_Badge.T_Badge" }
  ]
}
~~~

## 资产与身份

| 名称 | 示例与含义 |
| --- | --- |
| SDK 插件 | 由游戏方提供，插件名标识安装的 SDK。 |
| 作者工程 | `ScoreEcho.uproject` 决定显示名、文件名前缀及打包请求的 `pluginName`。 |
| 源资产 | `Content/UI/T_Badge.uasset` 在作者工程中为 `/Game/UI/T_Badge.T_Badge`，保存后使用软对象路径。 |
| 持久身份 | 首次打包时若缺少 `[Mod] Guid`，打包器会写入 `Config/DefaultGame.ini`。将此文件纳入版本控制，跨平台、跨版本沿用同一个非零 GUID。 |
| 运行时 | 打包器把已保存的包迁移到临时内容插件，插件名为 `Mod_<32 位小写十六进制 GUID>`。典型路径为 `/Mod_<guid>/UI/T_Badge.T_Badge`，准确后缀以迁移映射为准。 |

纯内容 Mod 可省略 `Source/`。打包后的资产需要使用者，例如获准的内容槽或 Patch。仅挂载不会自动更换纹理、生成 Actor 或打开地图。请使用本工程的路径，清单重映射会拒绝含 `:` 的子对象路径。

## 迁移旧原生 Mod

1. 移除原生库、直接 C ABI 头文件、手写函数表与 `UMF_OpenGameInstanceV0`。打包不再回退到 DLL、SO 或 Dylib。
2. 将注册代码改写为 SDK 扩展类和生成的回调。多层扩展类中的共享逻辑可提取到普通辅助类，受影响的蓝图需重新指定已发布的 SDK 父类。
3. 用受支持的 SDK 操作替换平台服务，使用匹配的发行 SDK 重新编译源码并 Cook 受影响的资产。现有原生二进制不能直接重新封装成 WASM。

## 安装与分发

1. 点击工具栏的 **打包Mod**。编辑器先保存工程。纯 WASM 工程直接打包。含资产时，在对话框中选择一个可用目标，确认预览的文件名和版本后点击 **打包 Mod**。编辑器优先选中本机目标。缺少所需平台时，安装对应的 UE 平台支持和 SDK。iOS 与 iPadOS 需要使用 Mac。
2. 从 `Saved/PackagedMods/` 取得产物。纯 WASM 包名为 `<工程名>-<版本>.mod`，含资产的包名为 `<工程名>-<版本>-<平台>-<架构>.mod`。首次打包从 `1.0.0` 开始。为同一版补充其他目标时沿用最新版本，重新打包同一目标或纯 WASM 时递增版本。通知可用于取消任务或打开输出目录。失败时查看 `Saved/ModPackaging/<任务>/Editor.log` 和 `Result.json`。
3. 查看任务 `Result.json` 中的 `artifact` 和 `sha256`。将原始归档和摘要交给游戏方审查。仅固定版本无法批准 Cooked 内容，纯 WASM 也可能受许可名单约束。
4. 关闭游戏，使用游戏提供的导入器或安装路径。Windows 和 Linux 默认使用实际游戏可执行文件旁的 `Mods/`。macOS 打包游戏使用 `<UserSettingsDir>/<游戏工程名>/Mods/`。移动端使用游戏认可的导入流程。验证替换版本时重启游戏进程。
5. 各目标分别分发匹配归档，纯 WASM 仅需一份。列出游戏及 SDK 版本、Mod GUID 和版本、依赖、必需权限、目标和摘要。同版跨平台包使用相同 Mod 版本。工具栏根据现有输出文件名推算下一版，请另行保留发行记录。

## 诊断

| 现象 | 排查与处理 |
| --- | --- |
| 缺少工具、父类或 API | 核对 Editor BuildId、启用的插件、`DevelopmentEditor` 和公开的 `GameExport` 类型。若游戏尚未导出，请游戏方提供新 SDK。 |
| 编译失败 | 从 `Saved/ModPackaging/<任务>/Editor.log` 中的首个编译错误入手。核对 SDK 包含、直接父类、生成头文件名、禁止的导入和编译器。 |
| Cook 失败 | 检查目标、UE 平台 SDK、已保存资产、缺失引用和输出目录写权限。`Result.json` 提供任务结果。 |
| `Untrusted` 或 `BackendUnavailable` | 游戏需要已批准的归档及授权，或匹配的 Pak/IoStore 环境。向发行方提供确切摘要、目标和诊断信息。 |
| 已加载但无效果 | 在游戏提供的日志中查找 `LogModLoader` 和 `LogModExtensionHost`，核对启用方案、必需 Mod、World 就绪、源对象、阶段及权威端，触发实际玩法操作。 |

安装方式和可获取的日志以游戏支持说明为准。在线[常见问题](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/FAQ.zh-CN.md)和[故障排查](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Troubleshooting.zh-CN.md)描述开发分支，请按发行方构建选择匹配的框架标签。

## 无界面打包

自动化任务使用相同的制作工程和发行 SDK。v0 请求中的 `packageProject` 为 `true`，`pluginName` 为工程名。相对路径以制作工程为基准。提供尚未使用的输出路径，`extensionsFile` 可填写扩展清单的路径。超时为 1 至 1440 之间的整数分钟。

`cookTarget` 为必填字符串。纯 WASM 工程填写空字符串 `""`。含资产时填写一个目标，可用值为 `Win64/x64`、`Linux/x64`、`Android/arm64`、`IOS/arm64`、`Mac/x64` 或 `Mac/arm64`。每个目标独立提交一次请求，保持相同的 `pluginName` 和 `modVersion`，为 `outputFile` 指定不同的文件名。

~~~json
{
  "format": "UMF.ModPackageBuildRequest",
  "schemaVersion": 0,
  "packageProject": true,
  "pluginName": "ScoreEcho",
  "modVersion": "1.0.0",
  "cookTarget": "Win64/x64",
  "extensionsFile": "",
  "outputFile": "Saved/PackagedMods/ScoreEcho-1.0.0-Win64-x64.mod",
  "timeoutMinutes": 120
}
~~~

~~~text
UnrealEditor-Cmd "<path-to-ScoreEcho.uproject>" -run=ModPackage -Request="<Request.json>" -unattended -NullRHI
~~~

请求示例假定有已保存内容。制作本教程第一个 Mod 时改用 `"cookTarget": ""`，输出文件名去掉目标后缀。命令行工具在请求文件旁写入 `Result.json`。查看 `status`（`Packaged` 或 `Failed`），失败时查看 `error`，成功时查看 `artifact` 和 `sha256`。需要扩展声明时显式填写 `extensionsFile`。
