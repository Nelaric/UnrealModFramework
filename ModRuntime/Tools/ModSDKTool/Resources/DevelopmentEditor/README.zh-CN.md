<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# 模组开发 SDK 编辑器

## 一次打包

1. 在游戏方提供的 UE 制作环境中启用发行套件附带的游戏 SDK 和 ModDevelopmentSDKEditor。普通开发版 SDK 可以编辑内容，正式打包还需要游戏方发布的服务。
2. 选择已启用、带独立包根的纯内容插件，或选择 **打包当前工程内容**。保存资产或地图。工程模式会在任务目录把 /Game 资产迁移到以工程名命名的插件，并更新扩展和生命周期路径。
3. 需要原生回调时，把 C17 或 C++20 源码放到与 Content 平级的 Native 目录。使用游戏 SDK 的公开头文件和版本 2 扩展清单。无需构建动态库。
4. 点击 **Mod → 打包 Mod…**，填写三段式版本号，按需选择扩展清单、输出目录和超时，点击 **开始打包**。游戏方的服务会收到所选 Content 的资产、Native 源码及逻辑声明，请先确认有权提交这些内容。
5. 结果默认为 `Saved/PackagedMods/<名称>-<版本>.mod`。已有输出不会被覆盖。Windows 和 Linux 上放入游戏可执行文件旁的 Mods 目录。Mac 上放入 `~/Library/Application Support/Epic/<游戏工程名>/Mods`。

SDK 自动连接游戏方配置的服务。只有全部目标构建并通过校验，才会发布正式包。取消、超时或传输失败时，未发布的 .partial 文件不可加载。任务日志和 Result.json 位于 `Saved/ModPackaging/<任务编号>`。节点故障请将任务日志交给游戏方。

## 无界面操作

在新的任务目录中写入下列请求，然后运行命令。工程模式将 packageProject 设为 true，pluginName 填工程名称。相对路径从作者工程解析。

```json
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
```

```text
UnrealEditor-Cmd <AuthorProject.uproject> -run=ModPackage -Request=<Request.json> -unattended -NullRHI
```

## 扩展声明

逻辑清单支持独立的 schema 1 和 2。发行 SDK 自动补全省略的签名，拒绝与游戏契约不一致的值。

- `contracts`：每项包含生成的 Hook/Event `id`，以及填入 `signature` 字段的 SDK `signatureHash`。
- `dependencies`：每项包含 `modId`，以及可选的 `minimum`（包含下界）、`before`（排除上界）和 `required`（默认为 `true`）。
- `services`：每项包含服务 `id`、提供者 Mod ID（`provider`）、生成的 `typeId` 与调用表 `signature`，并支持相同的可选版本范围和必需性字段。
- `content`：每项包含 `slot`、`id`、`action`（支持 `provide`、`replace` 或 `disable`）以及可选的 `priority`。`provide` 和 `replace` 要求 `asset` 指向本包内的软对象路径。
- `patches`：每项包含 `id`、`anchor` 和一种效果，可通过 `actorClass` 生成 Actor。版本 2 还支持用 `componentClass` 在宿主开放的挂接点添加场景组件，或用 `dataId` 与 `dataAsset` 注册已 Cook 的数据资产。可选字段包括 `conflictKey`、`required` 以及同一锚点下的 `after`（Patch ID 列表）。版本 2 额外支持通过 `requiresServices` 引用本包已声明的服务依赖，以及通过 `waitSeconds` 为可选 Patch 的首次锚点设置等待时间（大于 0 且不超过 3600 秒）。
- `provides`（版本 2）：每项包含服务 `id`、`typeId`、`version` 以及可选的 `signature`、`permission` 和 `patch`。指定 `patch` 时，框架会将服务绑定到对应 Patch 生成的 Actor 上；通过注册回调提供的服务则必须与清单声明一致。
- `incompatible` 与 `requiredGrants`（版本 2）：`incompatible` 列出互斥的 `modId`，`requiredGrants` 列出挂载前所需的权限 `id`，宿主会在挂载前统一检查。

在 `UModInstance` 的 **On Mod Register** 事件中，调用 **Register Mod Extension** 并传入 SDK 生成的 ID 即可完成注册。观察函数接收与 SDK 一致的标量；修改函数接收并返回同类型标量；取消函数接收该标量并返回 Bool，其取消值由注册节点的 Float 参数指定，应选用可精确表示的数值。发布规则 `Immediate` 会同步调用监听器，`NextTick` 则将标量复制到当前 World 的有界队列中。返回的订阅令牌可用于退订；当宿主为通道开启立即退订时，本轮发布会跳过尚未执行到的已退订回调。跨 Mod 服务由提供者在 **On Mod Register** 中通过 **Provide Mod Service** 节点或 C++ 的 `Provide` 方法登记，需传入实现宿主 World 接口的服务对象、SDK 类型契约中的 `id` 与 `serviceSignature`，以及服务版本。消费者可在 **On Mod Bind** 中使用 SDK 生成的 **Acquire Service** 节点获取同一类型化 API 对应的服务引用。

值结构体载荷会复制公开的标量字段及受支持的嵌套结构体。在独立制作工程中，蓝图回调接收 SDK 按扩展 ID 生成的值结构体，并在 **On Mod Register** 中完成订阅；结构体修改回调返回同类型结构体，取消回调则返回完整的取消结果。UObject 回调接收 `FModPayloadObject`，并通过生成的 `ProjectPayload_<View>` 节点读取只读视图，视图的有效期仅持续至本次回调返回。

### 独立原生回调

包含 SDK 提供的 `ModExtensionABI.h` 和 `<工程名>.modextensionsabi.h`，并使用 `UMF_EXTENSION_EXPORT` 与 `UMF_EXTENSION_CALL` 导出 `UMF_RegisterExtensionsV1`。注册前先校验宿主表版本和结构体大小，再使用生成头文件中的精确 ID 和签名注册回调。将同一契约加入包的 schema 2 扩展清单，通过生成的宿主函数表调用游戏 API。UObject 和 UE C++ 类由宿主管理。

游戏方须发布 Pak 版本并授予原生代码执行权限。回调只可依赖宿主允许的系统库。编译、链接和 macOS 库签名由发行方管理。

- 注册入口会在 Game Thread 上为每个 World 调用一次，由宿主签发会话和独占注册令牌。可选的 `Close` 回调会在所有在途调用排空之后、共享库引用释放之前执行。扩展必须在 `Close` 返回前结束自身派发的所有后台工作。
- 输入、输出、对象和续调令牌仅在当前回调期间有效。`Wrap` 须使用生成头文件中声明的精确大小调用一次 `Next`。`Replace` 与 `Wrap` 返回 `UMF_ExtensionWrite` 及完整结果；在获得授权的前提下，`Pre` 可返回 `UMF_ExtensionStop` 及取消结果。
- 结构体线格式采用生成 C 头文件中定义的无填充小端布局，布尔值占 1 字节，对象值以 64 位不透明句柄表示。回调可通过 `FindHostQuery` 接通生成的客户端 API，并使用 `ObjectContext` 与句柄调用只读方法。
