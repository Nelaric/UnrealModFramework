<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Tools.md) | 简体中文

# 文件与命令行工具

[文档首页](../README.zh-CN.md) · [游戏开发者指南](../GameDeveloperGuide.zh-CN.md) · [配置](Configuration.zh-CN.md) · [SDK 打包](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#无界面打包)

## 选择工具

在游戏编辑器用 **Mod → 生成 Mod SDK** 生成作者插件。在作者编辑器用 **打包Mod** 生成 `.mod`，该操作调用 SDK 的 `ModPackage` 命令行工具。Mod 作者无需检出框架或安装 ModTool。

游戏构建和自动化使用 **ModTool**。示例假定其目录已加入 `PATH`。将尖括号内的值换成实际路径，含空格时保留引号。使用与构建机匹配的可执行文件。

| 位置 | 内容 |
| --- | --- |
| `<游戏>/Plugins/ModFramework/Tools/` | 预构建发行包的 `ModTool.exe` 或 `ModTool`。仓库和开发导出包位于 `Tools/build/ModTool/`。 |
| `<游戏>/Intermediate/ModTools/` | `Sources/` 为生成源码，`ModHeaderTool/` 为目标输入，`SDKContracts/` 为作者契约工作目录，`DevelopmentSDK/` 为任务状态。 |
| `<游戏>/Saved/ModTools/DevelopmentSDK/<平台>/<插件>/` | 工具栏生成的完整插件，平台名例如 `Windows_x86_64`。`Manifest.json` 记录构建和能力。 |
| `<作者工程>/Saved/ModPackaging/<任务>/` | 工具栏任务的 `Request.json`、`Editor.log` 和 `Result.json`。直接运行命令行工具时，结果写在请求文件旁。 |
| `<作者工程>/Saved/PackagedMods/` | 最终归档。游戏端见[安装路径](../GameDeveloperGuide.zh-CN.md#安装与准入-mod-包)。 |

## 构建与诊断宿主

四组命令分别为 `header`、`source`、`build` 和 `sdk`。当前修订的完整定义见[命令表](../../UnrealPlugins/ModFramework/Tools/Source/App/CommandDefinition.cpp)。下列命令分别使用各自的必需输入，可单独执行。

~~~text
ModTool build build-project-host --engine "<UE>" --project "<game.uproject>" --target ScoreGameEditor --platform Win64 --configuration Development --architecture x64
ModTool header scan --project "<game.uproject>" --metadata-options "<MetadataOptions.json>"
ModTool header check-metadata-options --project "<game.uproject>" --metadata-options "<MetadataOptions.json>"
ModTool build hash-file --file "<archive.mod>"
~~~

将目标名换成实际 Editor 目标。匹配编辑器的 `ModExportOptions` 命令行工具写入 `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json`。`scan` 执行词法扫描，常规 UHT 构建通过生成请求调用 `header generate` 解析声明。`source analyze-hooks` 读取含编译信息的 Hook 分析请求。生成请求应与目标配套使用。`build` 组的元数据命令用于在构建间传递经过核对的 Editor 输入。

语法错误返回 64。`check-metadata-options` 在快照缺失或过期时返回 2。结合退出码、诊断流及结构化结果判断成功与否。进度输出到标准错误。文件摘要只标识具体字节。

## 选择 SDK 流程

~~~text
ModTool sdk build-author-sdk --project "<game.uproject>" --engine "<UE>"
ModTool sdk build-development-sdk --project "<game.uproject>" --engine "<UE>"
ModTool sdk plan-bundle --project "<game.uproject>"
ModTool sdk build-bundle --project "<game.uproject>"
ModTool sdk inspect-bundle --bundle "<bundle>"
~~~

- **作者插件**使用工具栏对应的 `build-author-sdk`，它准备导出契约并面向选定 Editor 构建。成功后查阅 `Intermediate/ModTools/DevelopmentSDK/AuthorResult.json`。提供 WASM 时，发行方可指定 `WASI_SDK_PATH`，或由工具准备固定版本的 WASI SDK 33。
- **开发集成**使用 `build-development-sdk`，它在独立工作目录构建本机 Development Editor 和 Game 目标并验证 Game 运行时。查看返回路径和包清单中的 `capabilities`，区分 `hostFinalLinkVerified`、`gameSdkRuntimeBuilt` 和 `runtimeBindingVerified`。
- **复用现有产物**时先构建匹配的 Editor 和 Game。用 `plan-bundle` 校验生成输入，`build-bundle` 组装 SDK，`inspect-bundle` 查看结果。显式指定 SDK 版本时，常规包目录为 `Intermediate/ModTools/ModSDKTool/<插件>/<版本>/`。版本化包区分 `Host/Plugins/` 和 `Plugins/`，并携带 `Contract/SDKContract.json`。

## 发布暂存游戏

将包内宿主变体安装到游戏，启用运行时插件并构建通过链接验证的单体 Game。保留原始链接产物。按指定发行版本 Cook 并保留真实注册表。提供 WASM 工具时，在匹配的作者宿主上执行。

~~~text
ModTool sdk publish-game-release --bundle "<bundle>" --host-link-receipt "<link.json>" --asset-registry "<game>/Releases/<version>/<cook platform>/AssetRegistry.bin" --staged-project "<staged game project>" --support "<support.json>" --output "<new SDK directory>"
~~~

- 提供该 Development 或 Shipping Game 对应的 `UMF.UbtHostLinkReceipt` JSON。暂存工程须含 Cooked 内容。工具检查平台、架构和后端。注册表上级目录给出 Cook 平台和基础发行版本。
- 支持配置为 JSON 对象。无需覆盖时使用 `{}`。`macTeamId` 可提供 Mac 团队标识。`compatibility` 中以 `baseReleaseVersion` 或 `sdkVersion` 为键，可用 `minimum` 指定包含下界，用 `before` 指定不含上界。只声明经过验收的组合。
- 输出使用包与暂存区之外的全新目录。发行工具会在发行 SDK 中写入 `Plugins/`、`SDKContract.json`、`GameRelease.json` 和 `Releases/`。保持所有插件完整配套，避免覆盖已有发行版。
- 桌面端将 `ModRuntimeRelease.json` 随实际游戏可执行文件分发，Mac 应用放在 `Contents/Resources/` 下，Android 放在 `Content/` 下。iOS/iPadOS 使用 `Content/modruntimerelease.json`。移动端须在最终打包前包含该文件。文件缺失时加载器可从工程推导本地身份，文件格式错误则校验失败。

[发行实现](../../UnrealPlugins/ModFramework/Tools/Source/SDK/Packaging/ReleaseSDK.cpp) · [兼容性](../Compatibility.zh-CN.md) · [故障排查](../Troubleshooting.zh-CN.md)
