<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Tools.md) | 简体中文

# 文件与命令行工具

[文档首页](../README.zh-CN.md) · [游戏开发者指南](../GameDeveloperGuide.zh-CN.md) · [配置](Configuration.zh-CN.md) · [SDK 打包](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#无界面打包)

## 选择工具

在游戏编辑器里点 **Mod → 生成 Mod SDK** 生成作者插件；在作者编辑器里点 **打包Mod**（底层调用 SDK 的 `ModPackage` 命令行工具）打 `.mod` 包。Mod 作者不需要检出框架仓库，也不需要装 ModTool。

游戏侧的构建与自动化统一使用 **ModTool**。下面示例假定它所在目录已加入 `PATH`：把尖括号占位符换成真实路径，含空格时记得加引号，并选用匹配当前构建机的可执行文件。

| 位置 | 内容 |
| --- | --- |
| `<游戏>/Plugins/ModFramework/Tools/` | 预构建发行包里的 `ModTool.exe` 或 `ModTool`；仓库检出或开发导出包则在 `Tools/build/ModTool/`。 |
| `<游戏>/Intermediate/ModTools/` | 生成源码（`Sources/`）、目标输入（`ModHeaderTool/`）、作者契约工作目录（`SDKContracts/`）和任务状态（`DevelopmentSDK/`）。 |
| `<游戏>/Saved/ModTools/DevelopmentSDK/<平台>/<插件>/` | 工具栏生成的完整可拷贝插件（平台名如 `Windows_x86_64`），`Manifest.json` 记录了构建与能力信息。 |
| `<作者工程>/Scripts/Lua/` | [支持 Lua 的游戏](../../UnrealPlugins/ModExtensions_Lua/README.zh-CN.md)使用的脚本目录。编辑器提示文件位于 SDK 的 `Resources/Authoring/<key>/Generated/Game.lua`。 |
| `<作者工程>/Services/` | 从其他作者处导入的 `.modservice` 服务声明。 |
| `<作者工程>/Saved/ModPackaging/<任务>/` | 工具栏打包产出的 `Request.json`、`Editor.log` 和 `Result.json`；直接跑命令行工具时，结果写在请求文件同目录。 |
| `<作者工程>/Saved/PackagedMods/` | 玩家[安装 `.mod`](../GettingStarted/Player.zh-CN.md)。如果导出了服务，打包器还会在归档旁写出 `<工程名>.modservice`，并在结果的 `serviceDeclarations` 中给出路径。 |

## 构建与诊断宿主

ModTool 分 `header`、`source`、`build`、`sdk` 四组命令，当前修订的完整参数表见 [CommandDefinition.cpp](../../UnrealPlugins/ModFramework/Tools/Source/App/CommandDefinition.cpp)。下面每条命令只要输入齐全，都可以单独运行：

~~~text
ModTool build build-project-host --engine "<UE>" --project "<game.uproject>" --target ScoreGameEditor --platform Win64 --configuration Development --architecture x64
ModTool header scan --project "<game.uproject>" --metadata-options "<MetadataOptions.json>"
ModTool header check-metadata-options --project "<game.uproject>" --metadata-options "<MetadataOptions.json>"
ModTool build hash-file --file "<archive.mod>"
~~~

把示例里的目标名换成你实际的 Editor 目标。用匹配的编辑器跑 `ModExportOptions` 命令行工具会生成 `Intermediate/ModTools/ModHeaderTool/MetadataOptions.json`。`header scan` 只做词法扫描，正常 UHT 构建会拿生成请求调 `header generate` 解析声明，`source analyze-hooks` 则吃带编译信息的 Hook 分析请求——生成的请求要与对应目标配套使用。`build` 组里的元数据命令负责在多次构建间传递校验好的 Editor 输入。

命令行语法错误返回 64，`check-metadata-options` 遇到快照缺失或过期返回 2。判断结果时请同时看退出码、stderr 诊断和结构化输出（进度信息打印在 stderr）。`hash-file` 只对原始字节算哈希。

## 选择 SDK 流程

~~~text
ModTool sdk build-author-sdk --project "<game.uproject>" --engine "<UE>"
ModTool sdk build-development-sdk --project "<game.uproject>" --engine "<UE>"
ModTool sdk plan-bundle --project "<game.uproject>"
ModTool sdk build-bundle --project "<game.uproject>"
ModTool sdk inspect-bundle --bundle "<bundle>"
~~~

- **作者插件**：`build-author-sdk` 就是工具栏调用的命令，会准备好导出契约并针对选定 Editor 完成构建，成功后产出 `Intermediate/ModTools/DevelopmentSDK/AuthorResult.json`。需要 WASM 支持时，指定 `WASI_SDK_PATH` 或让工具自动准备固定版本的 WASI SDK 33。
- **开发集成**：`build-development-sdk` 会在独立工作区里编译本机 Development Editor 和 Game 目标，并校验 Game 运行时。查看返回路径和清单里的 `capabilities`，注意区分 `hostFinalLinkVerified`、`gameSdkRuntimeBuilt` 和 `runtimeBindingVerified`。
- **复用现有产物**：先编好匹配的 Editor 和 Game，再依次用 `plan-bundle` 校验输入、`build-bundle` 组装 SDK、`inspect-bundle` 检查结果。显式配了 SDK 版本时，包会落在 `Intermediate/ModTools/ModSDKTool/<插件>/<版本>/`，里面把 `Host/Plugins/` 与 `Plugins/` 分开，并附带 `Contract/SDKContract.json`。

## 发布暂存游戏

把包里的宿主变体装进游戏工程、启用运行时插件并编出通过链接验证的单体 Game，保留原始链接回执；再按指定发行版本 Cook 并留下真实的 `AssetRegistry.bin`。如果需要随包提供 WASM 工具链，就在匹配的作者宿主机上运行：

~~~text
ModTool sdk publish-game-release --bundle "<bundle>" --host-link-receipt "<link.json>" --asset-registry "<game>/Releases/<version>/<cook platform>/AssetRegistry.bin" --staged-project "<staged game project>" --support "<support.json>" --output "<new SDK directory>"
~~~

- `--host-link-receipt` 传该 Development 或 Shipping Game 对应的 `UMF.UbtHostLinkReceipt` JSON，`--staged-project` 指含 Cooked 内容的暂存工程；工具会核对平台、架构和后端，并从 `AssetRegistry.bin` 的父目录推导出 Cook 平台与基础发行版本。
- `--support` 传一个 JSON 对象，无需覆写时直接给 `{}`。`macTeamId` 可填 Mac 团队 ID；`compatibility` 下按 `baseReleaseVersion` 或 `sdkVersion` 键入区间，`minimum` 为闭下界、`before` 为开上界。只写你实际验收过的组合。
- `--output` 选一个在包和暂存区之外的空目录。命令会向发行 SDK 写入 `Plugins/`、`SDKContract.json`、`GameRelease.json` 和 `Releases/`——所有生成的插件保持整套配套，不要覆盖已有发行版。
- 桌面端把 `ModRuntimeRelease.json` 放在实际游戏可执行文件同级，Mac `.app` 放在 `Contents/Resources/` 下，Android 放在 `Content/` 下，iOS/iPadOS 用小写的 `Content/modruntimerelease.json`（移动端须在最终打 APK/IPA 前放进去）。缺文件时加载器会尝试从工程推导本地身份，文件损坏则会直接校验失败。

[发行实现](../../UnrealPlugins/ModFramework/Tools/Source/SDK/Packaging/ReleaseSDK.cpp) · [兼容性](../Compatibility.zh-CN.md) · [故障排查](../Troubleshooting.zh-CN.md)
