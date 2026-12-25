<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# ModExtensions_Convenience

游戏创建对象时就能用 `ModExtensions_Convenience` 选择资源或绑定成员。这个可选插件提供 C++ 和蓝图内容绑定，无需增加源码扫描步骤，也不会向作者 SDK 添加接口。

[游戏侧接入](../../Docs/GameDeveloperGuide.zh-CN.md#运行时绑定) · [作者资源约定](#mod-作者的资源约定) · [场景](#场景和数据) · [服务](#服务与对象) · [存档](#存档) · [联机](#联机)

在游戏工程中同时启用 `ModFramework` 和 `ModExtensions_Convenience`。只在游戏 `.cpp` 中调用时，在模块的 `.Build.cs` 中加入 `PrivateDependencyModuleNames.Add("ModConvenience");`，再包含 `ModConvenience.h`。示例中的类和成员由游戏定义。

## 内容槽

在游戏线程中绑定一次，World 就绪前后均可。在角色类中声明 `Mod::TContentSlot<USkeletalMesh> BodyMeshSlot;`，包含 `ModConvenience.h` 和对应的 UE 类型头文件。在公共头文件中公开槽位时，将 `ModConvenience` 加入模块的公共依赖。

~~~cpp
// 在 BeginPlay 中绑定。每个目标只需绑定一次。
BodyMeshSlot = Mod::BindContentSlot(GetMesh(), TEXT("Body/Hero"));

// 在 EndPlay 中停止更新，保留当前值。
BodyMeshSlot.RemoveBind();
~~~

绑定时自动保存原版资源。省略回调时自动应用，提供回调时由游戏决定何时应用。缺少候选、类型不匹配或最高优先级并列时回退到原版资源。核心槽明确禁用时选中空值。挂载的包需要先进入当前 World 的有效选择，原本要求重启的会话变更仍需重启。

### 变量和回调

可以直接绑定地址稳定的 `USkeletalMesh*` 或 `TObjectPtr<USkeletalMesh>` 成员。普通变量使用 UE 当前游戏 World，无法确定时绑定失败。在变量移动、销毁或回调捕获对象失效前调用 `RemoveBind()`。需要调用组件的设置函数时，直接传入组件。以下每行是一种独立用法。

~~~cpp
BodyMeshSlot = Mod::BindContentSlot(BodyMesh, TEXT("Body/Hero"));
BodyMeshSlot = Mod::BindContentSlot<USkeletalMesh>(BodyMesh, TEXT("Body/Hero"), [this] { RefreshPreview(); });
BodyMeshSlot = Mod::BindContentSlot(GetMesh(), TEXT("Body/Hero"),
    [this](auto Slot) { Preview(Slot.Get()); });
~~~

首次回调安排在绑定返回后的 World 更新中，届时可以使用已赋值的句柄。选中的资源、提供者或版本变化时触发通知，派发前的多次变化会合并。用 `Get()` 获取选中资源，`GetApplied()` 读取目标实际值，`GetDefault()` 获取原版资源。确认预览用 `Apply()`。要恢复原版再解绑，先调用 `ApplyDefault()`，再调用 `RemoveBind()`。首次解绑后所有副本同时失效，尚未派发的回调取消。重复绑定同一目标会替换旧绑定。销毁句柄不会自动解绑，请保存返回值。

用 `IsBound()`、`IsReady()`、`IsOverridden()` 和 `IsApplied()` 查询状态，`GetModId()` 和 `GetCandidates()` 查询来源。自定义 UObject 属性可以传入 `Mod::Property(Object, &UInventory::GetIcon, &UInventory::SetIcon)`。读取函数返回资源指针，写入函数接收原始指针，返回 void 或表示成功与否的布尔值。

### 蓝图与 C++ 目标

在 **Begin Play** 或 **Construct** 中创建 **Bind Content Slot**，将组件或控件接到 **Target**，填写 **Slot ID**，保存返回的 **Slot**。**Asset Type** 默认为 **Auto**。要改绑动画或材质，从同一节点的下拉框选择对应类型。节点会同步调整 **Slot**、**On Changed** 和所需参数引脚。绑定可写对象成员时，留空 **Target** 从当前蓝图的 **Variable** 中选择成员，也可以连接所属对象并选择 **Variable**。

两个事件都留空时自动应用。连接 **On Changed** 可接收带类型的槽位，展开高级引脚可使用无参事件 **On Changed Simple**。只连接其中一个事件。用 **Get** 预览，用 **Apply** 确认。在 **End Play** 或 **Destruct** 中对槽位调用 **Remove Bind**。绑定失败时返回空对象。

C++ 根据目标类型和可选的索引或名称选择 `Mod::TContentAdapter<目标类型, 资源类型>` 特化。下表中 `Id` 为内容键，回调可放在最后。显式写出默认类型也有效，例如 `Mod::BindContentSlot<USkeletalMesh>(GetMesh(), Id)`。

| C++ 调用 | 目标类型 | 资源类型 | 蓝图 Asset Type 和附加引脚 |
| --- | --- | --- | --- |
| `Mod::BindContentSlot(GetMesh(), Id)` | `USkeletalMeshComponent` | `USkeletalMesh` | Auto |
| `Mod::BindContentSlot(Weapon, Id)` | `UStaticMeshComponent` | `UStaticMesh` | Auto |
| `Mod::BindContentSlot<UAnimationAsset>(GetMesh(), Id)` | `USkeletalMeshComponent` | `UAnimationAsset` | Animation |
| `Mod::BindContentSlot(GetMesh(), Id, 0)` | `UMeshComponent` | `UMaterialInterface` | Material (Index) · Element Index |
| `Mod::BindContentSlot(GetMesh(), Id, TEXT("Armor"))` | `UMeshComponent` | `UMaterialInterface` | Material (Name) · Material Slot |
| `Mod::BindContentSlot(Decal, Id)` | `UDecalComponent` | `UMaterialInterface` | Auto |
| `Mod::BindContentSlot(MID, Id, TEXT("BaseColor"))` | `UMaterialInstanceDynamic` | `UTexture` | Auto · Parameter Name |
| `Mod::BindContentSlot(Audio, Id)` | `UAudioComponent` | `USoundBase` | Auto |
| `Mod::BindContentSlot(Trail, Id)` | `UNiagaraComponent` | `UNiagaraSystem` | Auto |
| `Mod::BindContentSlot(Emitter, Id)` | `UParticleSystemComponent` | `UParticleSystem` | Auto |
| `Mod::BindContentSlot(Avatar, Id)` | `UImage` | `UTexture2D` | Auto |
| `Mod::BindContentSlot<UMaterialInterface>(HealthBar, Id)` | `UImage` | `UMaterialInterface` | Material |

动画绑定只操作单节点播放器，不切换动画蓝图模式。按名称绑定的材质在模型变化后重新定位。动态材质中应已声明纹理参数。画刷适配器保留原有布局。插件使用 UMG。只有引擎包含 Niagara 且目标启用它时，才会提供 Niagara 适配器和对应的强类型引脚。编辑器模块提供蓝图成员选择器。

## Mod 作者的资源约定

使用游戏方公布的名称和资产类型。`Slots` 的权限取名称的第一段，`Body/Hero` 和 `Body/Merchant` 都使用 `Content.Body`。`Spawn`、`Attach` 和 `Data` 的权限取锚点名或集合名，将斜线换成点，再加上 `Patch.` 前缀。`Data` 路径中最后的文件名是条目 ID。资产对象名应与去掉扩展名的文件名一致。

| 游戏调用 | 作者工程中的资产 | 需要声明的权限 |
|---|---|---|
| `BindContentSlot(BodyMesh, TEXT("Body/Hero"))` | `Content/UMF/Slots/Body/Hero.uasset` | `Content.Body` |
| `BindContentSlot(BodyMesh, TEXT("Heroes/Quinn"))` | `Content/UMF/Slots/Heroes/Quinn.uasset` | `Content.Heroes` |
| `SpawnAnchor(Point, TEXT("Village/Merchant"))` | `Content/UMF/Spawn/Village/Merchant.uasset`，Actor 蓝图 | `Patch.Village.Merchant` |
| `AttachAnchor(Point, TEXT("Weapon"))` | `Content/UMF/Attach/Weapon.uasset`，场景组件蓝图 | `Patch.Weapon` |
| `ExtendData(this, TEXT("Recipes"), Recipes)` | `Content/UMF/Data/Recipes/Soup.uasset`，数据资产 | `Patch.Recipes` |

### 打包主角替换模型

1. 在装有游戏 SDK 的作者工程中，把符合游戏骨架要求的骨骼网格保存为 `/Game/UMF/Slots/Body/Hero.Hero`。
2. 让打包器能沿运行时引用找到模型。例如，在直接继承 SDK 公开父类的非抽象 Mod 蓝图中，新建一个 **Skeletal Mesh Object Reference** 类型的变量，在类默认值中选中 `Hero`，然后编译并保存蓝图。如果已有入包资产在运行时引用模型，可直接复用这条引用。
3. 在作者工程根目录的 `Extensions.json` 中声明以下权限。已有其他声明时合并到原文件中。游戏在会话准入时核对授权。

~~~json
{
  "schemaVersion": 3,
  "requiredGrants": [{ "id": "Content.Body" }]
}
~~~

用配套 SDK 打包。打包器会从已保存的 Mod 实现蓝图、脚本中收集到的类型化资产引用，以及核心 `content`、`patches` 声明引用的资产出发，沿运行时引用收集依赖。脚本已经提供模型的类型化引用时，可省去示例中的蓝图变量。**仅把资产放入约定目录并填写 `requiredGrants`，不会让打包器收录它。** 插件在运行时从已准入的包里查找路径和权限。漏写权限时会跳过该候选，声明了权限却未获批准时可能导致整个包无法通过准入。


同一项动态资源无需再写入 `content` 或 `patches`。这两个旧字段仍由核心在启动时校验。一个在核心准入时被拒绝的包不会进入插件。插件仅索引当前 World 已选中的包，按配置方案中的 LoadRank 从小到大处理。运行中可以增减绑定，改变核心会话的包集合仍然遵守原有的挂载规则。

## 场景和数据

~~~cpp
Mod::SpawnAnchor(SpawnPoint);
Mod::AttachAnchor(GetMesh(), TEXT("Weapon"), TEXT("hand_r"));
Mod::RemoveAnchor(GetMesh(), TEXT("Weapon"));
Mod::ExtendData(this, TEXT("Recipes"), Recipes);
Mod::BindData(this, &ThisClass::Recipes, TEXT("Recipes"));
~~~

省略锚点名时使用组件实例名。锚点以组件实例、操作、名称和 Socket 区分。仅权威端生成 Actor 和组件。组件销毁、Level 移除或主动解绑时，插件清理自己生成的效果。数据容器支持 `TArray<TObjectPtr<T>>`、`TMap<FName, TObjectPtr<T>>` 及其原始指针形式，T 是数据资产类。已有条目优先，持续绑定只撤销由它添加且仍匹配的条目。

## 服务与对象

~~~cpp
Mod::ProvideService<IInventoryService>(this, Inventory);
auto Service = Mod::GetService<IInventoryService>(this);
Mod::WhenServiceAvailable<IInventoryService>(this, &ThisClass::OnInventoryReady);
Mod::RemoveService<IInventoryService>(this);
~~~

上述游戏内接口要求实现对象为 UObject。消费方可以先取得句柄，每次使用前判断 `if (Service)`。提供者保持对象的 UE 引用。监听函数可接收接口指针、对应的 `TService<T>` 或不接收参数。同一对象每种接口保留一个监听函数。

跨 Mod 使用已有的导出类型和服务清单。游戏侧适配代码可以调用 `Mod::ProvideService(OwnerMod, TEXT("Inventory"), Instance)`、`Mod::GetService<UInventory>(ConsumerMod, TEXT("Inventory"))` 和 `Mod::RemoveService(OwnerMod, TEXT("Inventory"))`。消费结果为 `TModResult<FModRuntimeObject<UInventory>>`，检查 `IsSuccess()` 后再使用。晚到的服务依赖应声明为可选。启动必需依赖仍由核心校验。消费方在 `requiredGrants` 声明动态服务及被调用方法所需权限。服务撤销后重新获取视图。

~~~cpp
Mod::ExposeObject(this, TEXT("MainShop"), Shop);
auto* Found = Mod::FindObject<UShop>(this, TEXT("MainShop"));
auto Lease = Mod::Retain(Found);
Mod::HideObject(this, Shop);
Mod::ExposeFactory<UItem>(this);
auto* Item = Mod::NewObject<UItem>(this);
Mod::ExposePlayer(LocalPlayer);
~~~

别名、工厂和玩家查询作用于游戏侧的当前 World。声明处可见生成的 `TBindingTraits<T>` 时，公开对象还会注册为现有 API 宿主的 World 提供者。游戏侧的别名不会修改已经发布的 SDK 或核心的 NativeObjects、NativePlayers 授权表。服务和对象默认弱引用，主动持有的强引用应在不再需要时释放。

## 存档

~~~cpp
Coins = Mod::Load(this, TEXT("Coins"), 0);
Mod::Save(this, TEXT("Coins"), Coins);
Mod::BindSaveData(this, &ThisClass::Coins, TEXT("Coins"));
MOD_SAVE_DATA(Coins);
bool bSaved = Mod::SaveGameToSlot(this, SaveGame, SlotName, UserIndex);
auto* Loaded = Mod::LoadGameFromSlot(this, SlotName, UserIndex);
~~~

宏和显式绑定二选一。支持 UE 归档能读写的值和反射结构体。绑定字段与直接读写共用 GameInstance 当前选择的槽位，初始为用户 0 的 `UMF_Variables`。直接保存会立即写盘。游戏存档会一起保存原始 USaveGame 数据、版本信息、必需 Mod 和已绑定字段。支持读入普通 UE 存档，写入后使用插件接口读取。类型不兼容、缺少必需 Mod 或解码失败时返回空指针，保持原绑定值。游戏存档的捕获和兼容性判断使用就绪的 World。

## 联机

~~~cpp
Mod::EnableNetworkHandshake(this);
Mod::OnCompatibilityFailed(this, &ThisClass::OnModFailure);
auto Manifest = Mod::GetManifest(this);
auto Result = Mod::CheckCompatibility(this, RemoteManifest);
Mod::DisableNetworkHandshake(this);
~~~

在客户端与服务端对各自的 GameInstance 启用，后续标准 UE 连接生效。失败回调接收 `const FString&`。登录阶段核对游戏、导出契约和有序的 Mod 身份，PostLogin 后用仅连接所有者可见的 Actor 核对实际地图、World 计划与动态资源目录。第二阶段不匹配或超时会断开连接。若游戏尚未准备联机 World，检查时会尝试默认策略。自定义准入策略应由游戏先行建立。

这条便捷路径使用 UE 标准 PendingNetGame 和 GameMode 登录事件。需要在 Join 前完成全部玩法计划确认的项目，应继续在自己的连接流程里使用核心的 FModNetworkHandshake。
