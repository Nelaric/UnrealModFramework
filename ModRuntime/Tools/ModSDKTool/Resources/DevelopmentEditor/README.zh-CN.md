<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# Mod 作者指南

## 安装游戏 SDK

使用游戏发行方指定的 UE Editor 构建、平台和架构。将发行方提供的完整作者插件目录复制到独立 Mod 工程的 `Plugins/` 下。如果发行包提供 `Plugins/` 目录，将其中的插件一起复制并启用游戏 SDK 和开发编辑器插件。请将打包资源保留在提供 `DevelopmentEditor` 模块的插件中。

一个 `.mod` 文件内的 C++ 实现共用一份标准 WASM。纯 WASM 包可在与游戏和 SDK 兼容的所有支持目标上使用。只要包含蓝图、地图或其他 UE 资产，整个包就只适用于所选平台和架构。

| 工程内容 | 打包方式 |
| --- | --- |
| 纯蓝图或资产 | 仅 Cook UE 内容，不调用 WASM 编译器 |
| 纯 SDK C++ | 编译并链接一份 WASM，无需 Cook 资产 |
| SDK C++ 与 UE 内容混合 | 编译 WASM，为一个目标 Cook，并将两者写入同一个文件 |

### 选择扩展父类

GameInstance 生命周期类直接继承 **Mod Instance**（`UModInstance`），World 行为类直接继承 SDK 发布的行为父类。SDK 自身保留继承链。同一个 Mod 内，多个 C++ 类和多个蓝图类可以共用同一个 SDK 父类，各有独立实例和回调注册。例如，C++ 计数器和蓝图显示组件可以同时响应同一事件。两种语言沿用统一的 Hook 和 Event 顺序。

Mod 扩展类之间不能继续派生，蓝图也不能继承 Mod 自定义 C++ 扩展类。通用逻辑可放在普通辅助类中。游戏访问限于已发布的函数及宿主提供的对象。游戏对象属性不导出，Mod 自有变量、显式值参数和事件载荷仍然保留。

## 制作内容

用一个独立的 UE 工程制作一个 Mod。将资产和地图保存在工程的 `Content/` 下。工程名用作 Mod 名称，须以 ASCII 字母开头，并且最多包含 64 个 ASCII 字母、数字或下划线。打包器将 `/Game/` 下的工程内容映射到以工程名命名的 Mod 包根。

蓝图生命周期回调可写在直接继承 **Mod Instance** 的具体蓝图类中。把蓝图保存在工程内容中，打包器会自动收集这些类。

## 创建 Mod 行为蓝图

SDK 在 `Source/GameExport/Public` 下定义各个 UE 行为类。例如，`BP_ThirdPersonCharacter.h` 可以声明 `UBP_ThirdPersonCharacterModBehavior`，并包含其 SDK 父类头文件 `ExampleCharacter.h`。蓝图沿用 UE 的编译和 Cook 流程。生成的 `ExecuteHook_PostInit()` 入口负责派发 **Hook_PostInit** 覆写。

1. 在内容浏览器中新建 **蓝图类**。在 **所有类** 中搜索导出的行为父类，例如 **BP_ThirdPersonCharacter Mod Behavior**。把新蓝图保存到工程内容中。
2. 在 **我的蓝图 → 函数 → 覆写** 中选择公开事件，例如 `Hook_PostInit`。在覆写图表中直接在 **Self** 上调用继承来的 **Switch Character Gender** 成员节点。使用节点的 **Failed** 执行分支处理调用失败，从 API 定义的输出读取业务结果。蓝图变量属于当前 World 的 Mod 行为实例。

SDK 生成的覆写会随回调注册提交已发布的 Hook 或 Event ID 和签名。

宿主在准备 World 时独立激活每个具体行为实现。在同步回调内，行为实例的成员 API 使用当前回调的源对象。`Hook_On*` 覆写须调用一次 **Next Mod Hook**。宿主会校验 Hook 是否支持 Wrap，并应用针对当前 Mod 的权限限制。生成的覆写事件无载荷引脚。需要读取已声明的载荷或申请其他受支持的操作时，可使用下文的显式绑定。

在 C++ 覆写中，调用语法和普通成员函数一样。

```cpp
void Hook_PostInit() override
{
	SwitchCharacterGender(true);
}
```

在回调外，可以通过游戏授权的别名查找行为对象，获取带类型的 World 提供者或服务，或使用已发布函数返回的对象。处理失败分支后再使用结果。源对象、Mod 或 World 失效时绑定到期，借用对象随回调结束失效。

使用行为类的 `BindEvent_*()` 成员绑定委托，再把订阅令牌传给 `UnbindEvent()` 退订。绑定到对象的行为只接收该对象的事件。委托的接收者应是 Mod 实例、它的行为或它们拥有的对象。订阅某个游戏对象的事件需要该对象的 World 绑定。旧 SDK 图表使用的源对象节点和静态调用节点需替换为新的成员节点，再重新编译。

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

## 编写面向 WASM 的 C++20 Mod

将 C++20 Mod 行为写在独立工程的 `Source/<模块>/` 下，包含游戏 SDK 的行为头文件。`.generated.h` 应排在其他头文件之后。SDK 收集源单元并生成注册代码和各实现的创建入口。打包器将它们共同编译到 wasm32 目标。宿主对每个回调校验通道、签名、阶段和授权。

支持 C++ 的作者 SDK 包含 `Native/Include/SDK/Public/` 下的 `GameNativeSDK.h`、`ModWasmABI.h`、`ModWasmTypes.json`，以及 `Resources/Toolchains/Wasm/` 下匹配作者主机的编译工具。发行方组装时可以通过 `WASI_SDK_PATH` 指定解压好的兼容工具链，否则发行工具使用固定的 WASI SDK 33 归档。Mod 作者直接使用随包分发的 Clang、wasm-ld、头文件和静态运行库。

使用保留 RTTI、关闭 C++ 异常的单线程 C++20 子集。模块使用 SDK 生成的显式初始化与导出入口。宿主不提供 WASI 系统环境。避免依赖文件系统、网络、线程或原生 UE 库。若链接时出现不支持的导入或未定义符号，应移除对应依赖，或改用已发布的游戏函数。

将以下生命周期类保存为 `Source/MyMod/Public/Instances/MyMod.h`。GameInstance 实例激活后执行一次 `OnModLoadCompleted()`，可以在其中初始化 Mod 状态或写日志。`OnModWorldReady()` 和 `OnModWorldClosing()` 使用各自的 World 绑定。依赖 Actor 的操作可以在相应的玩法 Hook 中执行。所有 World 排空后调用 `OnModBeforeUnload()`。

```cpp
#pragma once
#include "ModInstance.h"
#include "MyMod.generated.h"

UCLASS()
class UMyMod : public UModInstance
{
    GENERATED_BODY()

public:
    void OnModLoadCompleted() override { UE_LOG(LogTemp, Log, TEXT("Mod loaded")); }
    void OnModWorldReady() override { UE_LOG(LogTemp, Log, TEXT("World ready")); }
    void OnModBeforeUnload() override { UE_LOG(LogTemp, Log, TEXT("Mod closing")); }
};
```

如果游戏发布了 `ExampleCharacter.h` 和 `ExampleHook` 的 Post 阶段，将以下类保存为 `Source/MyMod/Public/Characters/ModCharacter.h`。`Counter` 属于当前 Mod 实例。生成的 `SetHealth` 和 `GiveItem` 调用绑定到 Hook 获准使用的源对象。

```cpp
#pragma once
#include "ExampleCharacter.h"
#include "ModCharacter.generated.h"

UCLASS()
class UModCharacter : public UExampleCharacterModBehavior
{
    GENERATED_BODY()

public:
    void Hook_PostExampleHook() override
    {
        ++Counter;
        SetHealth(1000);
        GiveItem(TEXT("Diamond"), 64);
    }

private:
    UPROPERTY(Transient)
    int32 Counter = 0;
};
```

如果游戏为 `BP_ThirdPersonCharacter` 公开了 `Hook_PostInit` 和 `SwitchCharacterGender`，将下面的覆写保存到 `Source/TestMod/Public/Characters/UTestModCharacter.h`。打包器在 WASM 编译时解析 SDK 父类和模块 API 宏。

```cpp
#pragma once

#include "CoreMinimal.h"
#include "BP_ThirdPersonCharacter.h"
#include "UTestModCharacter.generated.h"

UCLASS()
class TESTMOD_API UTestModCharacter : public UBP_ThirdPersonCharacterModBehavior
{
    GENERATED_BODY()

public:
    void Hook_PostInit() override
    {
        SwitchCharacterGender(true);
    }
};
```

按游戏发布的声明使用 `Hook_PreExampleHook`、`Hook_OnExampleHook`、`Hook_PostExampleHook` 等阶段方法和 `Event_OnDeath` 等 Event 方法。每个实现独立注册自己的覆写，包括对 SDK 祖先类所声明回调的覆写。On 覆写默认包裹原操作，必须调用一次 `Next()`。需要调整时，类可以提供 `static constexpr Mod::Native::FExtensionOptions ConfigureExtension(FStringView Id, uint32 Stage)` 显式指定操作、优先级和顺序。包中声明的契约及宿主授权决定请求是否生效。`Bind_Event_OnDeath<&UReceiver::Method>(Receiver)` 将 World 内 Mod 自有对象的成员绑定到已发布的 Event，并返回可移动的订阅句柄。

将以下 Mod 自有数据类保存为 `Source/MyMod/Public/Data/PlayerData.h`。在 WASM 回调中通过 `Mod::Native::NewObject<UPlayerData>()` 创建实例。通过 `GetClass().FindProperty()` 或 `FindFunction()` 访问自己声明的成员。直接 C++ 操作和反射访问同一份字段数据。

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

`Serialize` 默认保存 `SaveGame` 字段。使用 `EModArchive::AllPersistent` 可同时保存其他可序列化字段。恢复数据时，`Transient` 字段保留当前值。归档存储已声明的标量和字符串值。运行时对象身份和订阅保留在 World 内。`CollectModGarbage()` 可在活动 World 中回收由反射强引用形成的循环。

`FindGameObject<T>()` 和 `TGameClass<T>` 使用游戏提供的别名。`TGameClass<T>` 可加载获准的蓝图类，并在游戏授予创建权限时构造实例。游戏视图提供对应的 SDK 描述。使用 `IsValid()` 校验借用的游戏视图，使用 `TStrongGameObject<T>` 请求获准的强引用租约。在游戏线程的回调期间执行绑定到 World 的操作。

如果 SDK 发布了本地玩家提供者 API，用游戏为该提供者开放的别名构造 `FGamePlayer`，再调用生成的方法。调用会在当前 World 解析别名，并使用该玩家获准的作用域。

## 迁移旧原生 Mod

1. 移除原生库、直接 C ABI 头文件、手写函数表与 `UMF_OpenGameInstanceV0`。打包不再回退到 DLL、SO 或 Dylib。
2. 将注册代码改写为 SDK 扩展类和生成的回调。多层扩展类中的共享逻辑可提取到普通辅助类，受影响的蓝图需重新指定已发布的 SDK 父类。
3. 用受支持的 SDK 操作替换平台服务，使用匹配的发行 SDK 重新编译源码并 Cook 受影响的资产。现有原生二进制不能直接重新封装成 WASM。

## 打包、安装与验证

首次打包会将 Mod 的 GUID 写入独立工程 `Config/DefaultGame.ini` 的 `[Mod]` 节。请将这个文件纳入版本控制，各平台和后续发行版本共用同一 GUID。工程名用于显示，资产挂载根为 `/Mod_<32 位小写 GUID>/`。清单中引用其他 Mod 时使用其 GUID。

1. 点击工具栏的 **打包 Mod**。编辑器先保存工程。纯 WASM 工程直接打包。含资产时，在对话框中选择一个可用目标，确认预览的文件名和版本后点击 **打包 Mod**。编辑器优先选中本机目标。缺少所需平台时，安装对应的 UE 平台支持和 SDK。iOS 与 iPadOS 需要使用 Mac。
2. 从 `Saved/PackagedMods/` 取得产物。纯 WASM 包名为 `<工程名>-<版本>.mod`，含资产的包名为 `<工程名>-<版本>-<平台>-<架构>.mod`。首次打包从 `1.0.0` 开始。为同一版补充其他目标时沿用最新版本，重新打包同一目标或纯 WASM 时递增版本。通知可用于取消任务或打开输出目录。失败时查看 `Saved/ModPackaging/<任务>/Editor.log` 和 `Result.json`。
3. 关闭游戏，将文件放进发行方指定的位置。默认在 Windows 或 Linux 上放入实际游戏可执行文件旁的 `Mods/`，在 macOS 上放入 `~/Library/Application Support/Epic/<工程名>/Mods/`。启动匹配的游戏发行版本，验证扩展及内容。加载失败时，在游戏日志中检查发行、依赖、授权或包身份冲突。验证新版本时启动新的游戏进程。

## 无界面打包

自动化任务使用相同的制作工程和发行 SDK。v0 请求中的 `packageProject` 为 `true`，`pluginName` 为工程名。相对路径以制作工程为基准。提供尚未使用的输出路径，`extensionsFile` 可填写扩展清单的路径。超时为 1 至 1440 之间的整数分钟。

`cookTarget` 为必填字符串。纯 WASM 工程填写空字符串 `""`。含资产时填写一个目标，可用值为 `Win64/x64`、`Linux/x64`、`Android/arm64`、`IOS/arm64`、`Mac/x64` 或 `Mac/arm64`。每个目标独立提交一次请求，保持相同的 `pluginName` 和 `modVersion`，为 `outputFile` 指定不同的文件名。

~~~json
{
  "format": "UMF.ModPackageBuildRequest",
  "schemaVersion": 0,
  "packageProject": true,
  "pluginName": "MyMod",
  "modVersion": "1.0.0",
  "cookTarget": "Win64/x64",
  "extensionsFile": "",
  "outputFile": "Saved/PackagedMods/MyMod-1.0.0-Win64-x64.mod",
  "timeoutMinutes": 120
}
~~~

~~~text
UnrealEditor-Cmd "<AuthorProject.uproject>" -run=ModPackage -Request="<Request.json>" -unattended -NullRHI
~~~
