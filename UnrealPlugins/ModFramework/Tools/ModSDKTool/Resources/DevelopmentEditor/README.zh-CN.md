<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# Mod 作者指南

这份指南直接随游戏 SDK 分发。配套的游戏构建、编辑器构建、公开接口、下载渠道和安装规则由游戏发行方提供。下面 `ScoreEcho` 示例里的类名和函数名仅供演示，实际开发请换成**你手里 SDK** 的真实声明。

[准备](#安装游戏-sdk) · [第一个 Mod](#第一个-mod) · [蓝图](#创建-mod-行为蓝图) · [WASM](#wasm) · [Lua](#lua) · [声明](#声明并绑定扩展) · [安装](#安装与分发) · [诊断](#诊断) · [自动化](#无界面打包)

## 安装游戏 SDK

1. 按发行方说明配齐一致的游戏版本、UE Editor **BuildId**、操作系统和架构。如果需要 Cook 资产，记得装上对应的 UE 平台组件与平台 SDK（iOS/iPadOS 需要在 Mac 上操作）。
2. 每个 Mod 单独建一个 UE 工程。跑本例时选**游戏 → 空白 → 蓝图**，起名 `ScoreEcho`，取消初学者内容，建好后关掉编辑器。工程名须以 ASCII 字母开头，后跟最多 63 个 ASCII 字母、数字或下划线，且不要和已装插件重名。
3. 把游戏方给的插件目录拷进 `.uproject` 同级的 `Plugins/`（如果发行包里整个 `Plugins/` 下有多个插件，一并拷过去）。重新打开工程，在**编辑 → 插件**里启用并按提示重启，确认关卡编辑器工具栏出现了 **打包Mod**。编译器、静态库和资源都留在提供 `DevelopmentEditor` 的那个插件里，别拆开。

~~~text
ScoreEcho/
  ScoreEcho.uproject
  Config/DefaultGame.ini
  Plugins/
  Content/
  Source/ScoreEcho/Public/
  Scripts/Lua/Main.lua
  Services/
  Extensions.json
  Saved/PackagedMods/
~~~

`Source/` 放 C++ 代码，`Scripts/Lua/` 放 Lua 脚本，`Services/` 放导入的服务声明，`Content/` 放 UE 资产。只需创建用到的目录。额外声明写进 `Extensions.json`。打包器会自动把 GUID 写进 `Config/DefaultGame.ini` 并创建 `Saved/PackagedMods/`。作者 SDK 要和游戏的宿主插件分开使用。

| 你提供的内容 | SDK 的处理方式 |
| --- | --- |
| 蓝图或其他 UE 内容 | 针对单个目标平台 Cook。 |
| SDK C++ | 把 C++ 类编译为一份 wasm32 程序。 |
| Lua（需要配套 SDK） | 打包 UTF-8 源文件，保留相对于 `Scripts/Lua/` 的路径。 |
| 多种内容混合 | 将所有实现放进同一个归档。只有包含蓝图等 UE 资产时才需要选 Cook 目标。 |

## 第一个 Mod

假设游戏开放了计分板的 `ChangeScore` Post Hook 和 `GetScore()` API，可以新建 `Source/ScoreEcho/Public/ScoreEchoBehavior.h`（需要 SDK 附带 WASM 工具链；如果只有蓝图 SDK，直接看下一节）：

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

保持 `Content/` 为空，点 **打包Mod**，按后文[安装与分发](#安装与分发)把 `Saved/PackagedMods/` 里的 `.mod` 装进游戏。触发改分后，在游戏日志里就能看到 `ScoreEcho score=` 和最新分数。如果游戏没开放这个 Hook，换成 `ModWasmTypes.json` 里列出的回调；或者用下面的 `UModInstance` 生命周期类，不依赖任何游戏 Actor 也能打日志。

### 选择扩展父类

GameInstance 级持久状态直接继承 **Mod Instance**（`UModInstance`），World 行为直接继承 SDK 公开的行为父类（SDK 自身的继承链照常可用）。同一个 Mod 里可以给同一个 SDK 父类写多个 C++ 类和蓝图类，各自有独立实例与回调——比如一个 C++ 计数器和一个蓝图显示类可以同时订阅同一个事件，跨语言共用同一套 Hook 和 Event 排序规则。

不要让 Mod 扩展类之间互相继承（包括蓝图继承 Mod 的 C++ 扩展类），公共逻辑抽到普通辅助类里就行。访问游戏一律走公开函数和宿主给的对象：游戏对象属性本身不导出，Mod 自有变量、值参数和事件载荷照常可用。

## 创建 Mod 行为蓝图

SDK 里的 `GameExport` 模块会在 `Source/GameExport/Public/` 下放出带反射的行为父类（游戏本体必须包含对应的宿主定义）。本例里游戏 Actor `AScoreBoard` 对应 `ScoreBoard.h`、`UScoreBoardModBehavior` 和类选择器里的 **ScoreBoard Mod Behavior**；如果公开的是蓝图投影 `BP_ScoreBoard`，则对应 `BP_ScoreBoard.h` 和 `UBP_ScoreBoardModBehavior`。

1. 在**内容浏览器 → 蓝图类 → 所有类**里选 **ScoreBoard Mod Behavior**，在 `Content/` 下保存一个具体蓝图类。
2. 到**我的蓝图 → 函数 → 覆写 → Hook_PostChangeScore**，在 **Self** 上拖出继承来的 `GetScore` 节点：成功分支接 **Print String**（开发版游戏），**Failed** 分支单独处理，最后编译并保存。
3. 针对游戏目标打包，安装 `.mod`，然后进游戏触发改分。如果同时装了 C++ 和蓝图两份示例，两边会作为独立监听者各自触发。

自动生成的覆写会自动登记 ID 和签名，由 `ExecuteHook_PostChangeScore()` 派发（不带载荷引脚）。同步回调期间，成员 API 直接作用在当前源对象上——先判调用有没有失败，再去读业务返回值。`On` **包装**回调里必须调用 **Next Mod Hook** 恰好一次，纯观察回调不用调。

在回调外面要访问对象，得用获准的别名、提供者、服务或 API 返回的对象（回调里借来的绑定一返回就失效）。World 绑定可以用 `BindEvent_*()` 订阅指定源，拿返回的令牌调 `UnbindEvent()` 退订。委托绑在 Mod 实例、行为类或它们拥有的对象上即可。升级旧蓝图时，把老的源对象获取节点和静态调用节点换成成员调用并重新编译。

## WASM

把 C++20 Mod 代码放在独立工程的 `Source/<模块>/` 下，包含游戏 SDK 的行为头文件，并把每个 `.generated.h` 放在最后一个 `#include`。SDK 会收集这些单元、生成注册和工厂代码，一起编译成 wasm32；运行时宿主会逐个核对回调的通道、签名、阶段和授权。

支持 C++ 的作者 SDK 包含 `Native/Include/SDK/Public/` 下的 `GameNativeSDK.h`、`ModWasmABI.h`、`ModWasmTypes.json`，以及 `Resources/Toolchains/Wasm/` 下匹配作者主机的编译器。组装 SDK 时发行方可以通过 `WASI_SDK_PATH` 指向本地解压的兼容 WASI SDK，否则由工具自动准备固定版本的 WASI SDK 33；作者直接用随包带的 Clang、wasm-ld、头文件和静态库就行。

代码跑在带 RTTI、关 C++ 异常的单线程 C++20 子集里，走 SDK 生成的显式初始化和导出入口。宿主不提供 WASI 系统环境，别依赖文件系统、网络、线程或原生 UE 库——链接报不支持的导入或未定义符号时，去掉对应依赖或改用游戏公开接口。

下面是个最简生命周期类，保存为 `Source/ScoreEcho/Public/Instances/ScoreEcho.h`：持久实例激活后跑一次 `OnModLoadCompleted()`（适合初始化全局状态或打日志），每个 World 在 `OnModWorldReady()` 和 `OnModWorldClosing()` 里拿到各自的 World 绑定，所有 World 排空后触发 `OnModBeforeUnload()`（跟具体 Actor 相关的逻辑放在玩法 Hook 里）：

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

扫描器会收集 `Source/<模块>/` 下包含 SDK 头文件的文件及其关联源码，但会跳过直接包含 `Engine/`、`GameFramework/`、`UObject/` 或 `Modules/` 头文件的客体源码（用 SDK 自带的 `CoreMinimal.h` 垫片拿基础类型即可）。想让反射生效，文件名要对得上、类定义在全局作用域且只有一个公开基类，并且把 `.generated.h` 放在最后。

`GameNativeSDK.h` 提供行为接口的 WASM 侧实现（本例把 `UScoreBoardModBehavior` 别名为 `AScoreBoard` 的 SDK 类型）。调用直接返回声明类型或 `void`；宿主拒调或响应非法会触发陷阱，所以只调用当前接收者有权访问的方法。SDK 字符串采用 UTF-8，文本写入拒绝内嵌 NUL 和超过 4096 字节的字符串。

只覆写游戏实际开放的阶段（`Hook_PreChangeScore` 和 `Hook_OnChangeScore` 只有启用时才存在）。`On` 覆写默认走 Wrap 模式，必须调一次 `Next()`。需要指定操作模式、优先级或顺序时，补上 `static constexpr Mod::Native::FExtensionOptions ConfigureExtension(FStringView Id, uint32 Stage)`（由宿主逐项校验）。对于公开的 `ScoreChanged` Event，可以直接覆写 `Event_ScoreChanged()`，也可以用 `Bind_Event_ScoreChanged<&UReceiver::Method>(Receiver)` 绑到 World 内的 Mod 自有对象上并保存好可移动的订阅句柄。

### Mod 数据与游戏对象

下面这个 Mod 自有数据类保存在 `Source/ScoreEcho/Public/Data/PlayerData.h`。在 WASM 回调里用 `Mod::Native::NewObject<UPlayerData>()` 创建实例，通过 `GetClass().FindProperty()` 或 `FindFunction()` 访问自己声明的成员——直接 C++ 读写和反射操作共用同一块存储：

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

`UCLASS()` 声明一个带单一公开基类的全局类，抽象辅助类可以标 `UCLASS(Abstract)`（参与注册的扩展依然必须直接继承获准的 SDK 父类）。反射字段支持布尔、定宽整数、浮点、UTF-8 `FString` 以及 Mod 对象的强弱引用；无歧义的反射实例方法支持这些类型的值或 `const` 引用入参，以及对应值或 `void` 返回。这些宏和生成成员都属于独立的 SDK 类型系统。

序列化用 `ModArchive.h` 里的 `Mod::Native::Serialize` / `Deserialize`，对象创建与垃圾回收包含 `ModNativeSDK.h`。默认只序列化标了 `SaveGame` 的字段，改传 `EModArchive::AllPersistent` 会连带保存其他可序列化字段；反序列化时 `Transient` 字段保持原值。归档只存声明的标量和字符串，运行时对象身份与订阅仍留在 World 里；活动 World 中可以调 `Mod::Native::CollectModGarbage()` 清理反射强引用环。

`Mod::Native::FindGameObject<T>(Alias)` 和 `Mod::Native::TGameClass<T>` 接收游戏开放的别名——游戏授予创建权限时，`TGameClass<T>` 还能加载获准蓝图类并构造实例。借来的游戏视图用 `IsValid()` 判空，需要强引用租约时用 `Mod::Native::TStrongGameObject<T>`；所有绑定到 World 的操作都要在 Game Thread 回调期间调用。

如果 SDK 公开了本地玩家提供者 API，拿对应别名构造 `FGamePlayer` 再调生成方法即可，调用会自动在当前 World 解析别名并使用该玩家的获准作用域。

## Lua

先在 SDK 中找到 `Resources/Authoring/<key>/Generated/Game.lua`。游戏本身也要包含 Lua 执行器。可以把生成的声明目录添加到 LuaLS 的工作区库中获取补全提示，声明文件应留在 Mod 脚本目录之外。

把下面的示例保存到作者工程的 `Scripts/Lua/Main.lua`，保持 `Content/` 为空。打包并安装生成的 `.mod` 后启动游戏，在会话开启时的日志里查找 `ScoreEcho loaded`。

~~~lua
function ModInstance:OnModLoadCompleted()
    Mod.Log("ScoreEcho loaded")
end
~~~

源文件使用 UTF-8 编码和小写 `.lua` 扩展名。打包器会识别直接写出的 `function ModInstance:OnModLoadCompleted()` 这类声明。在文件顶层定义函数、加载包内模块，在回调中访问游戏对象。例如 `require("Utils.Counter")` 会读取同一 Mod 的 `Scripts/Lua/Utils/Counter.lua`。归档包含可读源码，请勿在脚本中存放凭据。

如果 Mod 导出了服务，打包器会在归档旁生成 `<工程名>.modservice`。把它分享给其他作者。使用方将该文件放到自己工程根目录的 `Services/` 下，在合适的回调里用 `Mod.Service("Inventory")` 这样的字面量名称获取服务。玩家运行时需要安装提供服务的 `.mod`。

## 生命周期与授权

| 时机 | 适合做什么 |
| --- | --- |
| GameInstance 会话开启 | 在 `OnModLoadCompleted` 初始化持久状态（蓝图收到加载通知，WASM 覆写无参）。 |
| 每个 World | 在 `OnModRegister` 注册订阅并提供服务，在 `OnModBind` 获取服务。依赖 World 计划就绪的初始化放在 `OnModWorldReady`。 |
| 换图或退出 | 在 `OnModWorldClosing` 释放 World 句柄，切图后再重新拿绑定；会话结束时在 `OnModBeforeUnload` 释放剩余引用。 |

公开出来的函数依然可能受权限、玩家上下文、可写视图或权威端限制。清单只负责声明需求，真正放行的是游戏方——可用 ID、别名以及缺少可选依赖时的约定，请以发行方说明为准。

## 声明并绑定扩展

需要手动调用 **Register Mod Extension** 订阅回调，或者声明依赖、服务、内容槽、World Patch 时，把声明写进工程根目录的 `Extensions.json`（打包器会自动读取），`schemaVersion` 设为 `3`。省略的签名由发行 SDK 自动补齐，手动填错的签名会被拦下。打包器会收集 C++、蓝图和 Lua 的自动回调。

| 清单条目 | 声明内容 |
| --- | --- |
| `contracts` | SDK 里的 Hook 或 Event `id`；如果显式写了 `signature`，必须和 SDK 的 `signatureHash` 一致。 |
| `dependencies` | 必需或可选的 `guid`，`minimum` 含下界、`before` 不含上界，`required` 默认为 `true`。 |
| `services` | 服务 `id`、提供方 Mod GUID（`provider`）、SDK `typeId`、`serviceSignature`，以及与依赖项相同的版本区间和 `required` 字段。 |
| `provides` | 对外提供的服务 `id`、`typeId`、`version`，可选 `permission` 或承载用的 `patch`。 |
| `content` | 游戏 `slot`、逻辑 `id` 和 `action`（`provide`、`replace` 或 `disable`）。`provide`/`replace` 时 `asset` 填 Mod 内软对象路径，可选 `priority` 参与决议。 |
| `patches` | Patch `id`、获准的 `anchor` 和一项效果（`actorClass` 生成 Actor、`componentClass` 挂接组件，或 `dataId` + `dataAsset` 注册 Cooked 数据）。支持 `conflictKey`、`required`、同锚点顺序 `after`、`requiresServices`，以及可选 Patch 等待首个锚点的 `waitSeconds`（`> 0` 且 `<= 3600`）。 |
| `incompatible`、`requiredGrants` | 分别列冲突的 `guid` 条目以及游戏授权策略下必需的权限 `id` 条目。 |

在 **On Mod Register** 里用 **Register Mod Extension** 和 SDK 回调类型绑定获准的 Hook 或 Event 处理器，保存返回的令牌以便退订。观察者读取载荷，修改器返回匹配值，取消处理器在获准时返回合法结果。投影出来的 World 对象只读且回调结束即失效，用生成的投影节点读取即可。

在 **On Mod Register** 里用 **Provide Mod Service** 注册声明好的 World 服务（或由兼容 Patch Actor 提供），消费方在 **On Mod Bind** 里用 **Acquire Service** 拿到类型化绑定，仅在当前 World 内使用；玩法与资产引用在 **On Mod Before Unload** 里释放。

举个例子：假设游戏开了接受纹理的 `Badges` 内容槽，另一个 Mod 提供了可选联动，可以像下面这样写（把示例 GUID 换成对方 Mod 的真实持久 GUID，别写自己的）。把 `Content.Badges` 写进 `requiredGrants`，就能在游戏限制了本 Mod 且没给该权限时尽早被宿主拒掉。每个受支持的数组最多放 256 项：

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
| SDK 插件 | 游戏方提供，插件名用来标识所安装的 SDK。 |
| 作者工程 | `ScoreEcho.uproject` 决定显示名、包文件前缀和打包请求的 `pluginName`。 |
| 源资产 | `Content/UI/T_Badge.uasset` 在作者工程里的软对象路径是 `/Game/UI/T_Badge.T_Badge`，保存后直接引用。 |
| 持久身份 | 首次打包若缺少 `[Mod] Guid`，会自动写入 `Config/DefaultGame.ini`。把这个文件放进版本控制，跨平台跨版本始终沿用同一个非零 GUID。 |
| 运行时 | 打包器把已保存的包迁到临时内容插件 `Mod_<32 位小写 GUID>` 下，常见路径变成 `/Mod_<guid>/UI/T_Badge.T_Badge`（准确后缀按迁移映射确定）。 |

纯内容 Mod 不用建 `Source/`。打进去的资产仍要有消费方（比如内容槽或 World Patch），光挂载包不会自动替你换贴图、刷 Actor 或切地图。只引用本工程拥有的路径；清单重映射会拒掉带 `:` 的子对象路径。

## 迁移旧原生 Mod

1. 删掉原生动态库、直接包含的 C ABI 头文件、手写函数表和 `UMF_OpenGameInstanceV0`——新打包器不再回退到 DLL、SO 或 Dylib。
2. 把注册代码改写成 SDK 扩展类和自动生成的回调，把多层扩展继承里的公共逻辑抽到普通辅助类，并把受影响蓝图的父类直接改到公开 SDK 类。
3. 把平台 API 调用换成 SDK 支持的操作，用匹配发行 SDK 从源码重编并重 Cook 资产；旧原生二进制无法直接重打包成 WASM。

## 安装与分发

1. 点工具栏上的 **打包Mod**。编辑器先保存工程。纯程序包会立即打包，含资产时会弹出目标对话框。选好目标，核对文件名和版本号后再点 **打包 Mod**。列表里缺平台就补装对应 UE 平台支持与 SDK，iOS/iPadOS 必须在 Mac 上打包。
2. 到 `Saved/PackagedMods/` 取成品。纯程序包叫 `<工程名>-<版本>.mod`，含资产的包叫 `<工程名>-<版本>-<平台>-<架构>.mod`。版本号从 `1.0.0` 起算。给当前最新版补打其他平台会沿用这个版本，重打同一平台或纯程序包会自动升版本。失败时查 `Saved/ModPackaging/<任务>/Editor.log` 和 `Result.json`。
3. 从 `Result.json` 的 `artifact` 路径找到 `.mod`，通过游戏支持的渠道分享。`sha256` 标识确切归档。即使包中含有 Cooked 内容，UMF 也不要求逐版审批。
4. 关掉游戏，走游戏提供的导入器或放进 Mod 目录（Windows/Linux 默认在实际游戏可执行文件同级的 `Mods/`，macOS 打包游戏在 `<UserSettingsDir>/<游戏工程名>/Mods/`，移动端走游戏认可的导入流程）。测试替换版本时直接重启游戏进程。
5. 每个目标平台各发一份归档（纯程序包在兼容目标间只需一份），附上游戏和 SDK 版本、Mod GUID 与版本、依赖、所需权限、目标平台和 SHA-256。同版本不同平台的包保持相同 Mod 版本号；由于工具栏是靠扫描 `Saved/PackagedMods/` 里已有文件名来推下一版本号的，建议单独留一份发行记录。

## 诊断

| 现象 | 排查与处理 |
| --- | --- |
| 缺工具、父类或 API | 核对 Editor BuildId、已启用插件、`DevelopmentEditor` 和公开的 `GameExport` 类型；游戏确实没导出就找游戏方要新 SDK。 |
| 找不到 Lua 脚本 | 确认 SDK 支持 Lua，`Scripts/Lua/` 下的 `.lua` 文件使用 UTF-8，且至少包含一个 SDK 回调或服务提供者。只有辅助函数时不会生成实现。 |
| 编译失败 | 看 `Saved/ModPackaging/<任务>/Editor.log` 的第一条编译错误，排查 SDK 头文件包含、直接父类、生成头文件名、禁用导入和编译器版本。 |
| Cook 失败 | 检查所选目标、UE 平台 SDK、已保存资产、缺失引用和输出目录写权限，`Result.json` 里有任务摘要。 |
| `Untrusted` | 游戏没有授予所需权限，具体权限名见错误详情。 |
| `BackendUnavailable` | 检查游戏是否支持目标平台上选用的 Pak 或 IoStore 后端。 |
| 加载了却没生效 | 在游戏日志里查 `LogModLoader` 和 `LogModExtensionHost`，核对启用方案、必需 Mod、World 就绪状态、源对象、Hook 阶段与权威端，并确认游戏真的跑到了对应逻辑。 |

安装方式和日志位置以游戏方的支持文档为准。在线[常见问题](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/FAQ.zh-CN.md)和[故障排查](https://github.com/Nelaric/UnrealModFramework/blob/main/Docs/Troubleshooting.zh-CN.md)对应开发分支，查阅时请切到匹配发行方构建的 Git 标签。

## 无界面打包

自动化打包用同一套作者工程和发行 SDK。v0 请求里 `packageProject` 设为 `true`，`pluginName` 填工程名，相对路径以作者工程为基准，`outputFile` 指定一个尚未使用的输出路径，按需填 `extensionsFile`，`timeoutMinutes` 填 1 到 1440 之间的整数分钟。

纯程序包将 `cookTarget` 填为 `""`。含资产时填 `Win64/x64`、`Linux/x64`、`Android/arm64`、`IOS/arm64`、`Mac/x64` 或 `Mac/arm64` 之一。每个目标单独提交一次请求，共用相同的 `pluginName` 和 `modVersion`，各自指定不同的 `outputFile`。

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

上面示例假定工程里有已保存资产；跑纯 WASM 的 `ScoreEcho` 教程时，把 `cookTarget` 改成 `""` 并将 `outputFile` 里的平台后缀去掉。命令行工具会在请求文件旁边写出 `Result.json`：看 `status`（`Packaged` 或 `Failed`），失败看 `error`，成功取 `artifact` 和 `sha256`。需要附带 `Extensions.json` 时显式填好 `extensionsFile`。
