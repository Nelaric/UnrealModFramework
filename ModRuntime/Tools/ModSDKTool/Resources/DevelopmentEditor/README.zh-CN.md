<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# Mod 作者指南

## 安装游戏 SDK

使用游戏发行方指定的 UE Editor 构建、平台和架构。将游戏 SDK 插件复制到制作工程的 `<工程>/Plugins/`，启用后重新打开工程。C++ 模块在 `.Build.cs` 中依赖 `GameExport`，即可使用 SDK 的公开头文件和调用接口。若发行方的版本化套件另附 `ModDevelopmentSDKEditor` 插件，请一并安装和启用。

使用游戏发行 SDK 打包。Windows SDK 生成一个包含 Windows 和 Linux 的 x64、ARM64 四个目标的 `.mod`。macOS SDK 生成一个包含 Mac x64、ARM64 两个目标的 `.mod`。SDK 自动准备目标工具，并使用 UE 自带的 Python。资产和源码保留在本机。macOS 首次准备 Apple 工具时，按系统提示完成所需的授权。

## 制作内容

1. 创建或启用允许内容的纯内容工程插件，保留独立的 `/<插件名>/` 包根。所有资产位于 `/Game/` 中时，可使用 **打包当前工程内容**。打包器将工程内容映射到以工程名命名的 Mod 包根。工程名或插件名须以 ASCII 字母开头，并且最多包含 64 个 ASCII 字母、数字或下划线。
2. 保存至少一个资产或地图。使用发行 SDK 或发行方基础内容开放的游戏类型及资产。Mod 提供的资产须位于其独立包根下。
3. 使用扩展时，创建 JSON 清单，引用游戏 SDK 发布的 ID、类型和权限。蓝图生命周期回调应在选中的内容中创建继承 **Mod Instance** 的具体蓝图类。打包器在准备 Mod 时收集合格的类。

## 声明并绑定扩展

打包时选择清单。新声明使用 `schemaVersion` 2，编辑器接受 1 和 2。发行 SDK 为 Hook、Event 和服务契约补齐省略的签名，并拒绝不匹配的显式签名。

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

## 独立原生回调

使用允许作者构建原生扩展的 Pak 发行版本。在与 `Content/` 同级的 `Native/` 放置 C17 或 C++20 源码和头文件，并在版本 2 的声明中登记相同契约。SDK 按已发布的 C ABI 在本机编译各目标的原生库。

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
