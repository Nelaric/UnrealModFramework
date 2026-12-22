<!-- Copyright (c) 2026 Nelaric Contributors -->

# ModExtensions_Convenience

在游戏工程中启用 `ModExtensions_Convenience`，使用它的模块依赖 `ModConvenience`。在游戏 C++ 的实现文件中包含 `ModConvenience.h` 即可。插件只依赖运行时模块，沿用已有的 Mod 包、游戏导出与会话权限。已发布的独立作者 SDK 不会自动获得这些宿主 C++ 接口。

在游戏线程使用存活对象作为上下文。可以在 World 准备前后登记绑定，也可以在运行中创建、移除对象。一次读取只返回当时的结果。持续绑定会在 World 就绪时应用，在解绑或 World 关闭时撤销。不同 World（包括并行 PIE）各自管理内容、锚点和服务。

## 内容槽

以下调用相互独立。显式名称在移动游戏资源后仍然有效。

~~~cpp
Mesh = Mod::ContentSlot(this, TEXT("Body/Hero"), DefaultMesh);
Mesh = Mod::ContentSlot(this, DefaultMesh);
GetMesh()->SetSkeletalMesh(Mod::ContentSlot(this, TEXT("Body/Hero"), DefaultMesh));
Mod::BindContentSlot(this, &ThisClass::Mesh, TEXT("Body/Hero"));
Mod::UnbindContent(this, &ThisClass::Mesh);
~~~

成员绑定支持 `T*` 和 `TObjectPtr<T>`。它会写回字段。需要通知组件刷新时，游戏仍应在使用资源的地方调用组件的 Setter。未就绪、没有候选、最高优先级并列或类型不匹配时保留原资源。若已有同名核心槽的决议，优先采用它，包括禁用结果。可以通过 `Mod::TContentSlot<USkeletalMesh> Body(this, TEXT("Body/Hero"), DefaultMesh);` 查询 `Get()`、`GetDefault()`、`GetCandidates()`、`GetModId()` 和 `IsOverridden()`。

## Mod 作者的资源约定

将资产放进作者工程下列位置，并确保它们已被现有打包流程 Cook 到 Mod 包中。资产对象名与文件名一致。每个表格行是一个独立示例。

| 游戏调用 | 作者工程中的资产 | 需要声明的权限 |
|---|---|---|
| `ContentSlot(this, TEXT("Body/Hero"), DefaultMesh)` | `Content/UMF/Slots/Body/Hero.uasset` | `Content.Body` |
| `ContentSlot(this, DefaultMesh)`，原资源为 `/Game/Heroes/Quinn.Quinn` | `Content/UMF/Slots/Heroes/Quinn.uasset` | `Content.Heroes` |
| `SpawnAnchor(Point, TEXT("Village/Merchant"))` | `Content/UMF/Spawn/Village/Merchant.uasset`，Actor 蓝图 | `Patch.Village.Merchant` |
| `AttachAnchor(Point, TEXT("Weapon"))` | `Content/UMF/Attach/Weapon.uasset`，场景组件蓝图 | `Patch.Weapon` |
| `ExtendData(this, TEXT("Recipes"), Recipes)` | `Content/UMF/Data/Recipes/Soup.uasset`，数据资产 | `Patch.Recipes` |

例如，仅替换主角模型的 Mod 使用以下 `Extensions.json`。这里的 `requiredGrants` 由原有会话准入流程核准。受限游戏需要实际授予该权限。未声明对应权限的目录不会参与插件的自动发现。

~~~json
{
  "schemaVersion": 3,
  "requiredGrants": [{ "id": "Content.Body" }]
}
~~~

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
