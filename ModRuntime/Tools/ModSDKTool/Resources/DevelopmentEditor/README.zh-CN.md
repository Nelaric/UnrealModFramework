<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# Mod 作者指南

## 安装游戏 SDK

使用游戏发行方指定的 UE Editor 构建、平台和架构。将游戏 SDK 插件复制到制作工程的 `<工程>/Plugins/`，启用后重新打开工程。对于游戏 Editor 构建的开发 SDK，完成通知会打开该平台的固定插件目录。重建 SDK 时可以继续使用指向该目录的目录联接。C++ 模块在 `.Build.cs` 中依赖 `GameExport`，即可使用 SDK 的公开头文件和调用接口。若发行方的版本化套件另附 `ModDevelopmentSDKEditor` 插件，请一并安装和启用。

使用游戏发行 SDK 打包。Windows SDK 生成一个包含 Windows 和 Linux 的 x64、ARM64 四个目标的 `.mod`。macOS SDK 生成一个包含 Mac x64、ARM64 两个目标的 `.mod`。SDK 自动准备目标工具，并使用 UE 自带的 Python。资产和源码保留在本机。macOS 首次准备 Apple 工具时，按系统提示完成所需的授权。

## 制作内容

1. 创建或启用允许内容的纯内容工程插件，保留独立的 `/<插件名>/` 包根。所有资产位于 `/Game/` 中时，可使用 **打包当前工程内容**。打包器将工程内容映射到以工程名命名的 Mod 包根。工程名或插件名须以 ASCII 字母开头，并且最多包含 64 个 ASCII 字母、数字或下划线。
2. 保存至少一个资产或地图。使用发行 SDK 或发行方基础内容开放的游戏类型及资产。Mod 提供的资产须位于其独立包根下。
3. 使用扩展时，创建 JSON 清单，引用游戏 SDK 发布的 ID、类型和权限。蓝图生命周期回调应在选中的内容中创建继承 **Mod Instance** 的具体蓝图类。打包器在准备 Mod 时收集合格的类。

## 创建 Mod 行为蓝图

SDK 在 `Source/GameExport/Public` 下的独立头文件中定义各个 UE 行为类。`BP_ThirdPersonCharacter.h` 定义 `UBP_ThirdPersonCharacterModBehavior`，并包含其父类头文件 `ExampleCharacter.h`。继承这个 UE 反射父类的 C++ 模块声明 `GameExport` 和 `ModLoader` 依赖。以 `Hook_PostInit` 为例，调用走 `ExecuteHook_PostInit()`。蓝图覆写事件 **Hook_PostInit**，C++ 子类声明 `virtual void Hook_PostInit() override;`。默认的 `ExecuteHook_PostInit_Implementation()` 会调用这个虚函数。

1. 在内容浏览器中新建 **蓝图类**。在 **所有类** 中搜索导出的行为父类，例如 **BP_ThirdPersonCharacter Mod Behavior**。把新蓝图保存到选定打包的内容目录。
2. 在 **我的蓝图 → 函数 → 覆写** 中选择公开事件，例如 `Hook_PostInit`。在覆写图表中直接在 **Self** 上调用继承来的 **Switch Character Gender** 成员节点。图表需要处理调用失败时，可以使用节点的失败输出和错误码。蓝图变量属于当前 World 的 Mod 行为实例。
3. 把 Hook 或 Event ID 加入蓝图包的扩展清单，并在打包时选择该清单。如果 SDK 将继承的 Init Hook 标识为 `hook/ue.example.examplecharacter/init`，清单写法如下。

   ```json
   {
     "schemaVersion": 2,
     "contracts": [{ "id": "hook/ue.example.examplecharacter/init" }]
   }
   ```

宿主在准备 World 时，只激活同一 Mod 内每条继承链末端的具体类。子蓝图会继承父类的覆写。同一 Mod 内各个具体末端类分别拥有自己的实例。在同步回调内，行为实例的成员 API 使用当前回调的源对象。`Hook_On*` 覆写须调用一次 **Next Mod Hook**，宿主会校验 Wrap 授权。生成的覆写事件无载荷引脚。需要读取已声明的载荷或申请其他受支持的操作时，可使用下文的显式绑定。

在 C++ 覆写中，调用语法和普通成员函数一样。

```cpp
void Hook_PostInit() override
{
	SwitchCharacterGender(true);
}
```

在回调外，可以通过游戏授权的别名查找行为对象，获取带类型的 World 提供者或服务，或使用导出 API 返回的行为对象。例如，`UBP_ThirdPersonCharacterModBehavior::FindBP_ThirdPersonCharacter(Mod, Alias)` 返回带类型的指针，查找失败时返回空指针。需要保留引用时，放入 UE 跟踪的字段。源对象、Mod 或 World 失效时绑定到期。在回调中返回的借用对象沿用回调的有效期。C++ 成员调用可传入可选的 `int64* OutError`。

使用行为类的 `BindEvent_*()` 成员绑定委托，再把订阅令牌传给 `UnbindEvent()` 退订。绑定到对象的行为只接收该对象的事件。委托的接收者应是 Mod 实例、它的行为或它们拥有的对象。订阅某个游戏对象的事件需要该对象的 World 绑定。旧 SDK 图表使用的源对象节点和静态调用节点需替换为新的成员节点，再重新编译。

## 声明并绑定扩展

使用蓝图订阅、依赖、服务、内容槽或补丁时，打包时选择相应的清单。新声明使用 `schemaVersion` 2，编辑器接受 1 和 2。发行 SDK 会补齐省略的签名，并拒绝不匹配的显式签名。原生注册入口直接向宿主提交 Hook 和 Event 的签名。

| 清单条目 | 声明内容 |
| --- | --- |
| `contracts` | SDK 中的 Hook 或 Event `id`。若提供 `signature`，它须匹配 SDK 的 `signatureHash`。 |
| `dependencies` | 必需或可选的 `modId`。`minimum` 包含下界，`before` 不含上界，`required` 默认为 true。 |
| `services` | 服务 `id`、`provider` 中的提供者 Mod ID 和 SDK 的 `typeId`。签名使用 `serviceSignature`。版本范围和必需标记与依赖项相同。 |
| `provides` | 版本 2 声明提供的服务 `id`、`typeId` 和 `version`。可指定 `permission` 或作为提供者的 `patch`。 |
| `content` | 游戏定义的 `slot`、逻辑 `id` 和 `action`（`provide`、`replace` 或 `disable`）。提供或替换时，`asset` 须为 Mod 内的软对象路径。可选的 `priority` 参与内容槽决议。 |
| `patches` | Patch `id`、获准的 `anchor` 及一个效果。生成 Actor 使用 `actorClass`。版本 2 还支持 `componentClass` 挂接组件，以及 `dataId` 和 `dataAsset` 注册 Cooked 数据。`conflictKey` 和 `required` 指定冲突及失败策略，`after` 指定同锚点的顺序。版本 2 可用 `requiresServices` 要求已声明服务，或为可选 Patch 的首个锚点设置大于 0 且不超过 3600 的 `waitSeconds`。 |
| `incompatible`、`requiredGrants` | 版本 2 分别列出冲突的 `modId` 条目和必需的权限 `id` 条目。 |

在 **On Mod Register** 中，使用 **Register Mod Extension** 和 SDK 的回调类型绑定获授权的 Hook 或 Event 处理器。使用返回的凭证退订。观察者读取载荷，修改器返回匹配的值，取消处理器在获准时提供合法结果。World 对象投影只读，回调返回时失效。使用生成的投影节点读取它。

在 **On Mod Register** 中使用 **Provide Mod Service** 提供已声明的 World 服务，或声明兼容的 Patch Actor 作为提供者。消费者在 **On Mod Bind** 中使用 SDK 的 **Acquire Service** 节点获取匹配的类型化绑定。绑定只在该 World 使用。在 **On Mod Before Unload** 中释放玩法及资产引用。

## 编写 C++20 原生 Mod

将 C++20 Mod 类放在制作工程或所选内容插件的 `Source/<模块>/` 下。使用允许原生扩展的 Pak 发行版。打包器沿着已发布 Native SDK 的包含关系收集 Mod 文件，支持自定义嵌套目录和模块的公开、私有包含目录。打包时生成 `.generated.h` 并编译独立原生库。将每个生成头文件放在其他包含语句之后。只有原生覆盖的 Mod 可以直接从 C++ 源码打包。宿主在原生库注册回调时校验频道、签名、阶段和授权。

将以下生命周期类保存为 `Source/MyMod/Public/Instances/MyMod.h`。World 实例在注册后收到加载完成通知，在宿主完成计划准备后收到 World Ready，在宿主排空分发后收到卸载通知。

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
class UModCharacter : public UExampleCharacter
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

如果游戏为 `BP_ThirdPersonCharacter` 公开了 `Hook_PostInit` 和 `SwitchCharacterGender`，可将下面的 Native 覆写保存到 `Source/TestMod/Public/Characters/TestModCharacter.h`。Native SDK 打包器编译该覆写并生成注册代码。如果源文件命名为 `UTestModCharacter.h`，最后一条包含语句应使用 `UTestModCharacter.generated.h`。

```cpp
#pragma once

#include "BP_ThirdPersonCharacter.h"
#include "TestModCharacter.generated.h"

UCLASS()
class UTestModCharacter : public BP_ThirdPersonCharacter
{
    GENERATED_BODY()

public:
    void Hook_PostInit() override
    {
        SwitchCharacterGender(true);
    }
};
```

按游戏发布的声明使用 `Hook_PreExampleHook`、`Hook_OnExampleHook`、`Hook_PostExampleHook` 等阶段方法和 `Event_OnDeath` 等 Event 方法。SDK 为同一 Mod 的具体末端扩展类创建自动实例，并注册实际使用的覆写，包括继承的覆写。On 覆盖默认包裹原操作，必须调用一次 `Next()`。需要调整时，类可以提供 `static constexpr Mod::Native::FExtensionOptions ConfigureExtension(FStringView Id, uint32 Stage)` 显式指定操作、优先级和顺序。包中声明的契约及宿主授权决定请求是否生效。`Bind_Event_OnDeath<&UReceiver::Method>(Receiver)` 将 World 内 Mod 自有对象的成员绑定到已发布的 Event，并返回可移动的订阅句柄。

将以下数据类保存为 `Source/MyMod/Public/Data/PlayerData.h`。在原生回调中通过 `Mod::Native::NewObject<UPlayerData>()` 创建实例。通过 `GetClass().FindProperty()` 或 `FindFunction()` 访问已声明成员。直接 C++ 操作和反射访问同一份字段数据。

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

`UCLASS()` 声明拥有一个公开 SDK 基类的全局作用域类。使用 `UCLASS(Abstract)` 标记用于复用的基类。前端支持标记了反射的实例字段及无歧义实例方法。字段支持布尔值、定宽整数、浮点、UTF-8 `FString` 以及 Mod 对象的强引用和弱引用。反射函数接收受支持的值或常量引用，返回值或 `void`。这些宏与生成的成员属于独立 SDK 类型系统。

`Serialize` 默认保存 `SaveGame` 字段。使用 `EModArchive::AllPersistent` 可同时保存其他可序列化字段。恢复数据时，`Transient` 字段保留当前值。归档存储已声明的标量和字符串值。运行时对象身份和订阅保留在 World 内。`CollectModGarbage()` 可在活动原生 World 中回收由反射强引用形成的循环。

`FindGameObject<T>()` 和 `TGameClass<T>` 使用游戏提供的别名。`TGameClass<T>` 可加载获准的蓝图类，并在游戏授予创建权限时构造实例。游戏视图提供对应的 SDK 描述。使用 `IsValid()` 校验借用的游戏视图，使用 `TStrongGameObject<T>` 请求获准的强引用租约。在原生回调期间的游戏线程执行绑定到 World 的操作。

如果 SDK 发布了本地玩家提供者 API，用游戏为该提供者开放的别名构造 `FGamePlayer`，再调用生成的方法。调用会在当前 World 解析别名，并使用该玩家获准的作用域。

## 直接使用 V1 C ABI

使用允许作者构建原生扩展的 Pak 发行版本。直接使用 C ABI 的 C17 或 C++20 源码和头文件放在与 `Content/` 同级的 `Native/` 下。每次注册提交已发布的 ID 和签名。SDK 按已发布的 C ABI 在本机编译各目标的原生库。

包含 `ModExtensionABI.h` 和 `<ProjectName>.modextensionsabi.h`。使用头文件中的导出和调用约定宏导出 `UMF_RegisterExtensionsV1`。注册确切的 ID 和签名前检查宿主调用表的版本和大小。使用生成的宿主函数表调用游戏 API。C++ 异常和对象布局留在所属库内，UE 对象由游戏持有。

注册与回调按 World 在 Game Thread 运行。缓冲区、对象和续调句柄仅在当前回调内借用。包装 Hook 时调用 `Next` 恰好一次。包装或替换返回 `UMF_ExtensionWrite`，并按生成的布局写入完整结果。获得许可时，`Pre` 回调可返回 `UMF_ExtensionStop` 和有效的取消结果。在途分发排空后运行已注册的关闭回调。该回调返回前须结束原生扩展自行启动的工作。

## 打包、安装与验证

1. 选择 **Mod → 打包 Mod…**。选择已启用的内容插件或当前工程内容，填写三段版本号，例如 `1.0.0`，按需选择清单，再点击 **开始打包**。SDK 在本机 Cook 资产并编译原生扩展。
2. 默认使用完成的 `Saved/PackagedMods/<名称>-<版本>.mod`，也可以使用选定的输出目录。发行 SDK 的全部目标通过后任务才成功。新构建使用新版本或新位置。出错时，可用 `Saved/ModPackaging/<任务>/Editor.log` 和 `Result.json` 向发行方报告。仅安装已完成的 `.mod` 文件。
3. 关闭游戏，将文件放进发行方指定的位置。默认在 Windows 或 Linux 上放入实际游戏可执行文件旁的 `Mods/`，在 macOS 上放入 `~/Library/Application Support/Epic/<工程名>/Mods/`。启动匹配的游戏发行版本，验证扩展及内容。加载失败时，在游戏日志中检查发行、依赖、授权或包身份冲突。验证新版本时启动新的游戏进程。

## 无界面打包

使用与交互打包相同的制作工程和发行 SDK。指定尚未使用的输出路径。版本 5 请求的相对路径以制作工程为基准。工程模式下，将 `packageProject` 设为 `true`，`pluginName` 设置为工程名。使用扩展时将 `extensionsFile` 设为清单路径。超时为 1 至 1440 之间的整数分钟。

~~~json
{
  "format": "UMF.ModPackageBuildRequest",
  "schemaVersion": 5,
  "packageProject": false,
  "pluginName": "MyMod",
  "modVersion": "1.0.0",
  "extensionsFile": "",
  "outputFile": "Saved/PackagedMods/MyMod-1.0.0.mod",
  "timeoutMinutes": 120
}
~~~

~~~text
UnrealEditor-Cmd "<AuthorProject.uproject>" -run=ModPackage -Request="<Request.json>" -unattended -NullRHI
~~~
