<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](GameDeveloperGuide.md) | 简体中文

# 游戏开发者指南

启用 ModRuntime、开放玩法能力、生成游戏 SDK，并发布版本匹配的游戏和 Mod 作者 SDK。UnrealModFramework 面向 UE 5.6.1 及更高版本。使用游戏构建所需的 UE 安装、平台 SDK 和工具链。按作者采用的 Editor 平台、架构和 BuildId 构建作者 SDK。

## 安装 ModRuntime

获取与构建机器操作系统和架构匹配的发行物。从框架仓库导出时，在仓库根目录运行以下命令。

| 构建平台 | C++20 工具链 | 准备工具 | 导出发行物 |
| --- | --- | --- | --- |
| Windows | MSVC 和 Windows SDK | `.\Setup.bat` | `.\Scripts\GetDevelopmentPlugin.bat` |
| Linux | GNU C++ | `sh Setup.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |
| macOS | Xcode 或命令行工具中的 AppleClang | `sh Setup.sh` | `sh Scripts/GetDevelopmentPlugin.sh` |

Setup 使用 CMake 3.20 或更高版本，并准备 libclang 和匹配的资源头。首次下载依赖需要网络。Release 工具位于 `ModRuntime/Tools/build/<tool>/`。导出命令将可分发插件写入 `ModRuntime/Intermediate/Dist/ModRuntime/`。

将发行物复制到 `<游戏>/Plugins/ModRuntime/`，在 UE C++ 工程的插件设置或 `.uproject` 中启用 `ModRuntime`。打开 Editor 前按[宿主构建流程](#构建宿主)编译。安装后的原生工具位于插件的 `Tools/build/<tool>/`。

## 开放能力并接入玩法

框架默认发现工程模块的导出。要按名称或描述文件路径纳入已启用插件，或排除模块，在 `.uproject` 旁放置 `<工程名>.modexport`。

~~~json
{
  "ExcludeModules": ["GameEditor"],
  "Plugins": ["Combat"]
}
~~~

在 `Config/DefaultGameMod.ini` 的 `[ModExportMetadata]` 节设置游戏专属选项。例如 `+APIPermissions=ScoreWrite` 添加权限选项。为公开能力发布稳定 ID、权限及受支持的签名。C++ 导出标记位于 `ExportMetadata`。直接调用子系统或加载器接口的游戏模块须声明对应的 `ModAPI` 或 `ModLoader` 依赖。

| 导出 | C++ 声明 | 接入方式 |
| --- | --- | --- |
| API | 包含 `ModExportMacros.h` 并用 `MOD_EXPORT_API` 标记公开成员。 | 注册有效提供者。生成后端使用同步 Game Thread 调用及 `ReturnError`。 |
| Hook | 用 `MOD_EXPORT_HOOK()` 标记实例成员。函数可以在类内、头文件中内联或在 `.cpp` 中定义。 | 从真实玩法路径调用。`NoPre`、`NoOn` 和 `NoPost` 分别关闭阶段。关闭全部三个阶段时保留原版操作，并从 SDK 省略该 Hook。 |
| Event | 使用 `MOD_EXPORT_EVENT` 标记受支持 World 类型上的发布入口。需要时用 `HostEndpoint` 命名端点。 | 在事实发生时调用发布入口。选择即时分发或在 World Tick 投递。 |

例如，在有 World 身份的反射 Actor 的公开区段声明下列成员，在 `.cpp` 中定义 `ChangeScore`，使其更新并返回分数，然后从玩法中调用。

~~~cpp
MOD_EXPORT_HOOK()
int32 ChangeScore(int32 Delta);
~~~

蓝图导出时，打开 **蓝图Mod导出**，创建独立声明并设置作用域、签名和权限。在 API 实现图中编写实现。将 **Hook Point** 或 **Publish Event** 接入玩法图，并为 Hook 提供原版逻辑。编译并保存资产。导出只收集已保存资产中接通的 Hook 和 Event。移动或重命名时保留已发布的身份。蓝图实例 API 接受标量输入和标量或空返回值。使用生成 SDK 支持的载荷和操作组合。

### 接入 World 就绪和关闭流程

1. 在 Game Thread 上使用 `UModAPIHostSubsystem::RegisterWorldProvider` 注册各个有效的 World API 提供者，并在所需期间保留注册。
2. 在 World 扩展子系统中定义内容槽、Patch 锚点和权限。开放玩法前以游戏的 World 策略调用 `UModExtensionSubsystem::Prepare`。准备成功并且 `IsReady` 后才允许玩家进入。用 `SetFailureHandler` 处理 World 的终止失败。分别处理包准入和 World 就绪结果。
3. 多人游戏将握手接入连接准入。登录时校验发行及契约身份，Join 前要求客户端确认就绪计划。加载存档时在应用 World 效果前校验发行物与必需 Mod，并提供 Mod 数据和持久引用的迁移。
4. 关闭时调用 `Stop` 停止接收并排空回调，同时清理游戏持有的引用。进入新 World 后重新获取绑定。变更包集合时，在全部 World 排空后调用 `EndExtensionSession`。替换已加载的原生版本时启动新进程。

API 参考提供可用接入入口及签名。 [API 参考](API/README.zh-CN.md)

为 C++20 原生作者在源类型上导出玩法 API、允许的 Hook 阶段和 Event。MDT 将这些声明生成为相应的 SDK 行为类。例如游戏中的 `AExampleCharacter` 对应作者在 `ExampleCharacter.h` 中继承的 `UExampleCharacter`。游戏端导出名称和签名决定作者可用的行为方法。`FString` 值参数和常量引用参数使用有长度限制的 UTF-8 传输。Hook 和 Event 覆盖中调用的 API 仍须通过其本身的授权。

如需提供对象操作，在 `Prepare` 前填写 `FWorldPolicy::NativeObjects`。每个别名对应确切导出的 World `TypeId` 和授予目标 Mod 的权限。设置弱引用 `Object` 后，Native SDK 和反射行为类的类型化查找节点都可以使用该别名。设置明确的 `FSoftClassPath` 以加载获准类，包括蓝图类。使用 `bCreate` 授权构造普通 UObject，使用 `bRetain` 授权强引用租约。通过 `bReadOnly` 控制别名是否允许经导出 API 修改对象。使用时校验注册的投影、当前 World 和授权。

对于已导出的本地玩家提供者，在 `NativePlayers` 中为其添加别名，指定确切的类型、本地玩家和授权。SDK 的 `FGamePlayer` 使用现有玩家作用域和提供者注册表。玩家或控制器发生变化时撤销原上下文。

World 计划和服务绑定通过验证后，Native SDK 生命周期实例收到 `OnModWorldReady`。`ReflectNativeMod` 可在游戏线程通过 V2 缓冲区协议访问指定 Mod 自有对象的反射。 [Native API 参考](API/README.zh-CN.md#native-sdk)

### 发布蓝图行为父类

MDT 使用与 Native SDK 相同的显式导出契约，在 `GameExport` 中生成具有 UE 反射的 `UModBehavior` 子类。发布匹配的作者 SDK，并在游戏发行版中安装其宿主版本。例如，公开投影 `BP_ThirdPersonCharacter` 在蓝图父类选择器中显示为 **BP_ThirdPersonCharacter Mod Behavior**，在 C++ 中使用 `UBP_ThirdPersonCharacterModBehavior`。继承的覆写作用于兼容的现有游戏角色。SDK 的版本化反射投影为旧生成名提供重定向。受影响的蓝图需在匹配的新 SDK 中打开并重新 Cook，再打包发布。 [Mod 作者指南](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#创建-mod-行为蓝图)

## 构建宿主

在每个使用 C++ 导出标记的模块中，把下面一行加到对应 `.Build.cs` 构造函数的末尾。

~~~csharp
ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
~~~

从 IDE 或 UE 自带的构建脚本构建 Editor 或 Game 目标即可。官方 UE 安装可以直接使用这项接入。插件在 UBT 构建期间扫描导出、生成绑定，并在工程的 `Intermediate/ModTools/Sources` 下准备编译副本。`.Build.cs` 同层的 `.cpp` 也会编译。缺少接入行时，构建会指出模块、`.Build.cs` 路径和需要添加的代码。

C++ 自动 Hook 接受非 `const` 的实例成员。参数个数可为零，返回值可为 `void`，各参数和返回值使用各自的 SDK 类型。SDK 无法编码的类型在声明处报错，诊断会标明函数及对应参数或返回类型。

UHT 调用 ModHeaderTool（MHT）校验活动 C++ 和已保存蓝图的导出，调用 ModSourceTool（MST）检查源级失败并准备 C++ Hook 源码。在诊断指出的声明或返回位置修正错误。发行物自动定位两项工具和 libclang。替换本地工具可设置 `UMF_MHT_EXECUTABLE` 或 `UMF_MOD_SOURCE_TOOL_EXECUTABLE`。替换 libclang 时，使用 `UMF_MHT_LIBCLANG` 和 `UMF_MHT_CLANG_RESOURCE_DIR` 指定配套库及资源目录。

遇到发现问题时，运行 `ModHeaderTool discover <game.uproject>` 查看选中模块和导出标记。检查声明及选项问题时，运行 `ModHeaderTool scan <game.uproject> <MetadataOptions.json>`。以下命令使用匹配的 Editor，默认将元数据选项写入 `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json`。宿主构建使用生成产物清单。

~~~text
UnrealEditor-Cmd "<game.uproject>" -run=ModExportOptions -unattended
~~~

## 生成并验证游戏 SDK

1. 在匹配的游戏 Editor 中选择 **工具 → 构建 Mod 开发 SDK**，按提示保存。过期 Editor 可能需要更新和重启。每次构建都使用同一个 `Saved/ModTools/DevelopmentSDK/<平台>/<插件名>` 目录。从编辑器的完成通知打开插件并复制到制作工程的 `Plugins` 目录，也可以让目录联接始终指向该固定插件目录。若某个 SDK 文件被占用导致构建受阻，关闭占用该文件的程序后重试。C++ 模块在 `.Build.cs` 中依赖 `GameExport`。构建记录和任务日志位于 `Intermediate/ModTools/DevelopmentSDK`。
2. 如需无界面构建并校验使用生成宿主 SDK 的 Game 链接，提供游戏工程及包括 AutomationTool 的完整 UE 构建工具。

   ~~~text
   ModSDKTool build-development --engine <UE-installation> --project <game.uproject>
   ~~~

3. 若需要显式版本输出，先构建原生 Development Editor 和 SDK 覆盖的 Game 目标，再在游戏的 `.uproject` 所在目录运行 `plan` 和 `build`。固定已发布身份或指定版本时，在 `Config/ModSDK.json` 设置 `pluginName`、`sdkVersion` 或 `nativeNamespace`。插件名或命名空间以字母开头，只用字母、数字或下划线，最多 80 个字符。SDK 版本由三段整数组成。按插件名和 SDK 版本复用已发布的 Bundle。需要发布变更后的输入时，使用新版本。

   ~~~text
   ModSDKTool plan
   ModSDKTool build
   ModSDKTool inspect --bundle <bundle-directory>
   ~~~

   制作插件的 **工具 → Mod SDK** 也能为所选游戏工程规划或构建 SDK。`inspect` 可以读取任一布局的 Bundle 的发布身份和能力。
4. 游戏使用 Bundle 的 `Host/Plugins/<游戏 SDK>/` 变体。准备游戏发行时会将其安装到发行构建。在使用匹配 Editor 的制作工程启用两个作者插件，即可使用导出的类型和扩展。随游戏发行数据一起发布本机打包 SDK，即可启用打包。

为指定 Editor 构建可独立安装的 `ModDevelopmentSDKEditor` 时，在对应平台执行下列命令，传入匹配的 .NET 宿主、AutomationTool 程序集、Editor 模块记录、架构和 MBT。输出为包目录中的制作插件。替换插件要求文件系统支持目录原子发布。游戏 SDK 作为独立插件一同交付。

~~~text
ModSDKTool build-editor --package <plugin-directory> --dotnet <dotnet> --automation-tool <AutomationTool.dll> --editor-modules <UnrealEditor.modules> --architecture <x64-or-arm64> --mbt <ModBuildTool>
~~~

## 准备游戏基础发行

| Mod 制作 Editor | 单个 `.mod` 包含的目标 |
| --- | --- |
| Windows | Win64/x64、Win64/ARM64、Linux/x64、LinuxArm64/ARM64 |
| macOS | Mac/x64、Mac/ARM64 |

游戏开发者在 Windows 上准备四个 Windows/Linux 发行目标，在 macOS 上准备两个 Mac 发行目标。构建机使用 Python 3.11 或更高版本、匹配的框架工具及包含目标引擎库、编译器和 Shader 工具的 UE。组内各目标使用同一基础发行版本及 SDK 契约。可构建 Development 或 Shipping，使用 Pak 或 IoStore。含原生扩展的 Mod 需要包内各目标均使用 Pak。 [UE Linux 工具链](https://dev.epicgames.com/documentation/unreal-engine/linux-development-requirements-for-unreal-engine) · [UE macOS 要求](https://dev.epicgames.com/documentation/unreal-engine/macos-development-requirements-for-unreal-engine)

从框架仓库根目录运行命令。使用已校验的版本化 SDK Bundle 和匹配的游戏源码。游戏工程初始副本应尚未安装生成的宿主 SDK。下例准备 Windows/Linux 发行。

~~~json
{
  "project": "D:/Game/MyGame.uproject",
  "editorTarget": "MyGameEditor",
  "gameTarget": "MyGame",
  "engine": "D:/UE/Engine",
  "mdt": "D:/UMF/ModSDKTool.exe",
  "bundle": "D:/SDK/MyGameSDK",
  "configuration": "Shipping",
  "backend": "Pak",
  "release": "1.0.0",
  "targets": ["Win64-x64", "Win64-arm64", "Linux-x64", "LinuxArm64-arm64"]
}
~~~

~~~text
python ModRuntime/Packaging/Worker.py prepare game.json D:/Releases/1.0.0
~~~

准备 macOS 发行时，将 `targets` 设为 `["Mac-x64", "Mac-arm64"]`，并使用匹配的 Mac 引擎和 SDK Bundle。命令构建和 Cook 各游戏目标，并写入 `Stage/`、`SDK/` 和 `Cook.json`。分发对应的 `Stage/` 时随游戏保留 `ModRuntimeRelease.json`。发布作者 SDK 时使用发行根目录。

默认接受与已安装游戏的 `baseReleaseVersion` 和 `sdkVersion` 一致的版本。需要兼容范围时，在 `game.json` 的 `compatibility` 下设置相应字段。例如 `"compatibility": {"sdkVersion": {"minimum": "2.0.0", "before": "3.0.0"}}` 接受 2.0.0 起、低于 3.0.0 的 SDK 版本。范围边界和参与比较的版本均使用三段数字。命令会把范围写入 `ModRuntimeRelease.json`。

## 发布本机打包 SDK

提供可分发的 Cook 工程，使用与游戏发行一致的 `.uproject` 文件名和 Game 目标。工程包含 SDK 宿主的预编译 Editor 模块、UAT 所需的目标规则、供无加密 DLC 使用的 Cook 配置及开放给 Mod 作者的基础内容。发布命令会将该工程复制到作者 SDK。

在 `toolchains` 目录中准备对应制作 Editor 的工具。

- Windows 使用 LLVM-MinGW 的 Windows UCRT 发行，解包到 `Windows/`，使 `Windows/bin/` 包含 `x86_64-w64-mingw32-clang++.exe` 和 `aarch64-w64-mingw32-clang++.exe`。将匹配的 UE Windows 宿主 Linux 交叉工具链放入 `Linux/`，其中直接包含 `ToolchainVersion.txt` 和两个目标 sysroot。随工具链保留分发声明。SDK 自动为打包进程选用这些工具。 [LLVM-MinGW 发行](https://github.com/mstorsjo/llvm-mingw/releases)
- macOS 使用目录下的 `Xcode.json`。在 `url` 提供匹配的 Apple 签名 Xcode `.xip` 的获授权 HTTPS 下载地址，在 `sha256` 提供其小写 SHA-256 摘要。SDK 自动选用机器上的兼容 Xcode，或在用户资源库中缓存下载的 Xcode，并在需要时准备 Metal 组件。Apple 可能要求在本机完成首次启动授权。 [选择 Xcode](https://developer.apple.com/documentation/xcode/configuring-command-line-tools-settings) · [Apple Metal 组件](https://developer.apple.com/documentation/xcode/downloading-and-installing-additional-xcode-components)

在游戏开发者机器上准备以下 `sdk.json`。

~~~json
{
  "bundle": "D:/SDK/MyGameSDK",
  "releases": "D:/Releases/1.0.0",
  "cookProject": "D:/AuthoringCookProject/MyGame.uproject",
  "toolchains": "D:/AuthoringToolchains"
}
~~~

~~~text
python ModRuntime/Packaging/Worker.py publish sdk.json D:/SDK/Author
~~~

分发各制作 Editor 对应的 `Author/`。输出的两个插件包含匹配的 Cook 工程、基础发行数据、原生头文件和 SDK 管理的工具。作者在制作工程安装插件后，用匹配的 Editor 在本机 Cook 和封包。

在 macOS 游戏中启用本机编译的原生 Mod 库时，游戏的 Apple 库验证策略须允许加载这些库。配置了 `macTeamId` 的发行要求原生库使用游戏方签名团队，本机打包支持内容类 Mod。 [Apple 库验证](https://developer.apple.com/documentation/bundleresources/entitlements/com.apple.security.cs.disable-library-validation)

## 安装与准入 Mod 包

已发布的 `.mod` 是单文件 UMFMOD v5 归档。逻辑清单记录 Mod 身份、版本、包命名空间、生命周期及扩展声明。索引记录各目标的 Cooked 载荷、游戏发行身份和完整性摘要。各目标也可以包含独立原生库。扩展声明版本独立于归档版本。

加载器按宿主平台和架构选取载荷。游戏和 SDK 兼容性由已安装游戏的版本或配置的版本范围决定。选中的载荷须使用宿主的 UE 构建和 Cooked 后端。未加密的 Cooked 内容须位于各自独立包根。包根或路径冲突会导致准入失败。

| 宿主 | `ModRuntimeRelease.json` 的位置 | 顶层 `.mod` 文件目录 |
| --- | --- | --- |
| Windows 和 Linux | 实际游戏可执行文件旁 | 该可执行文件旁的 `Mods/` |
| macOS | 签名应用内的 `Contents/Resources` | `~/Library/Application Support/Epic/<工程名>/Mods/` |
| Windows PIE | `<工程>/Binaries/Win64/` | `<工程>/Binaries/Win64/Mods/` |

Windows PIE 须启用 **Allow Cooked Content in the Editor**。IoStore Editor 使用 `-UsePaks -UseIoStore` 启动。若需加载无版本 Cooked 资产，在 `Config/DefaultEngine.ini` 的 `[ConsoleVariables]` 节加入 `s.AllowUnversionedContentInEditor=1`。

在 `Config/DefaultGame.ini` 的 `[ModLoader]` 节设置策略。

| 目的 | 设置 |
| --- | --- |
| 关闭启动发现或目录监听 | `bLoadAtStartup=False` 或 `bWatchForChanges=False`。 |
| 选择一个集合并指定必需 Mod | `+EnabledMods=<ModId>` 和 `+RequiredMods=<ModId>`。用 `bEnableAllMods=False` 并保持启用列表为空来选择空集合。 |
| 固定精确归档 | `+PinnedArchives=<ModId>=<归档 SHA-256>`。 |
| 启用归档许可名单 | 使用打包结果中的 `sha256`，为每个批准包添加 `+TrustedPackageSha256=<digest>`。名单有内容时默认启用。`bEnforcePackageAllowlist=True` 即使名单为空也强制匹配。`False` 关闭检查。 |
| 授予玩法能力 | `+ExtensionGrants=<ModId>=<权限 ID>`。 |
| 在匹配的 Pak 发行中使用原生代码 | SDK 使用 C ABI 头文件编译，并检查各目标原生库。通过游戏的归档策略和玩法授权控制准入及扩展访问。原生库具有游戏进程权限。 |
| 准入注册表不同的兼容目标或获准的等价归档 | 各兼容目标的 `NetworkBaseCompatibilitySha256` 均设置为获准的共同摘要。对于获准的等价 Mod 发行，使用 `+GameplayReleases=<归档 SHA-256>=<ReleaseId>=<兼容性 SHA-256>`。 |

游戏代码可在开放玩法前于 Game Thread 调用 `IModLoaderModule::LoadPackage` 或 `LoadDirectory`，并处理完成结果。监听目录可发现新包。验证替换版本时启动新进程。

## 验证完整发行

1. 用匹配的 Editor 打开干净的制作工程，安装并启用对应发行 SDK 中 `Author/Plugins/` 下的两个插件。创建并保存独立包根下的纯内容工程插件，以及其中的测试资产或地图。
2. 若验证 Event，在内容插件中创建继承 **Mod Instance** 的具体蓝图类。在 **On Mod Register** 中用 **Register Mod Extension** 注册游戏 SDK 的 ID 和匹配的观察回调。创建版本 2 扩展清单 `{"schemaVersion":2,"contracts":[{"id":"<published-event-id>"}]}` 并填入实际 ID。SDK 会补齐签名。在游戏中授予能力，并观察测试是否收到 Event。
3. 选择 **Mod → 打包 Mod…**，选择内容插件，输入三段版本号（例如 `1.0.0`），按需选择清单后开始打包。SDK 在本机构建该套件的全部目标。完整包默认位于 `Saved/PackagedMods/<名称>-<版本>.mod`。出错时查看 `Saved/ModPackaging/<任务>/Editor.log` 和 `Result.json`。
4. 将完整包安装到匹配的暂存游戏。检查准入、资产发现和加载、材质、World 行为、一个未授权或不兼容的场景，以及关闭行为。使用原生回调、多人或存档时分别验收。按实际引擎、架构、配置、内容后端及渲染环境记录已验证的发行组合。链接、Cook 和归档检查分别覆盖各自阶段。

作者 SDK 随附独立指南，供编写完整扩展清单及使用原生回调。 [Mod 作者指南](../ModRuntime/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)
