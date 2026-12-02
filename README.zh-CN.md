<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# UnrealModFramework

[![版本](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fapi.github.com%2Frepos%2FNelaric%2FUnrealModFramework%2Fproperties%2Fvalues&query=%24%5B0%5D.value&label=version&color=blue)](https://github.com/Nelaric/UnrealModFramework/custom-properties)
[![UE 5.6+](https://img.shields.io/badge/UE-5.6%2B-313131?logo=unrealengine&logoColor=white)](UnrealModFramework/UnrealModFrameworkDev.uproject)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![PRs welcome](https://img.shields.io/badge/PRs-welcome-brightgreen.svg)](CONTRIBUTING.zh-CN.md)
[![发行版本](https://img.shields.io/github/v/release/Nelaric/UnrealModFramework?include_prereleases=true&display_name=tag)](https://github.com/Nelaric/UnrealModFramework/releases)

UnrealModFramework 让 Unreal Engine 游戏向模组开放 C++ 与蓝图 API、Hook 和 Event。游戏接入 `ModRuntime` 后即可校验并挂载 `.mod` 包，在 World 内运行模组扩展；模组作者则在独立的 UE 工程中使用目标游戏生成的 SDK 与独立构建的制作插件 `ModDevelopmentSDKEditor`。项目开发工程引擎为 UE 5.6。

## 快速开始

1. 将适合构建主机的 ModRuntime 发布包安装到 UE C++ 工程的 `Plugins/ModRuntime`，并启用插件。
2. 使用 `ModExportMacros.h` 中的宏声明 C++ 导出，或在蓝图编辑器的 **蓝图Mod导出** 面板中保存声明。
3. 在游戏 Editor 中选择 **工具 → 构建 Mod 开发插件**。验证通过的开发套件发布到 `Saved/ModTools/DevelopmentKit`。

启用插件后可以先打开一次 Editor。如果首次构建 Editor 前已经添加了 C++ 导出，请使用 MBT 的 `build-project-host` 准备模块规则并构建。菜单从当前 Editor 提取已保存的蓝图声明，校验 Editor 与 Game 契约后生成开发套件。宿主状态过期时，任务会先请求确认，再关闭并重启 Editor，必要时对真实目标执行一次原地增量构建。独立命令还可以验证链接后的 Game Runtime。[模板工程与 CI 命令](Test/ZeroConfigHost/README.md)

### 构建仓库工具

克隆仓库并进入根目录，安装构建主机对应的 C++20 工具链后运行 Setup。

```sh
git clone https://github.com/Nelaric/UnrealModFramework.git
cd UnrealModFramework
```

| 构建主机 | C++ 工具链 | Setup |
| --- | --- | --- |
| Windows | MSVC 与 Windows SDK | `.\Setup.bat` |
| Linux | GNU `g++` | `sh Setup.sh` |
| macOS | Xcode 或 Xcode 命令行工具提供的 AppleClang | `sh Setup.sh` |

在 macOS 上，Setup 和宿主构建默认使用当前选定的开发者目录。如果已设置 `CXX`，请将其指向 AppleClang。

Setup 会复用缓存或 `PATH` 中的 CMake 3.20 及以上版本；若未找到，则下载锁定版本并校验 SHA-256。构建生成器优先选用 Ninja，未安装时在 Windows 上回退至 NMake，在 Linux 和 macOS 上回退至 Make。[CMake 包清单](Setup/CMakePackages.txt)

对于 x64 与 ARM64 的 Windows、Linux（glibc）和 macOS 主机，Setup 还会下载并校验 LLVM 21.1.8 的 `libclang` 及配套 Clang 资源头文件，缓存至 `.tools/libclang/` 供离线复用，并写入供 UHT 自动读取的相对路径文件。首次下载需要联网。[libclang 包清单](UnrealModFramework/Plugins/ModRuntime/Tools/LibClangPackages.txt)

Setup 会将四个独立工具的 Release 可执行文件构建至 `UnrealModFramework/Plugins/ModRuntime/Tools/build/<工具名>/`。

### 构建开发宿主

运行 Setup 后，在完整的 UE 5.6.1 或已验收的 Editor SDK 上使用 MBT 导出元数据。正常 Editor 和 Game 构建各自验证 Bundle，并独立生成其原生绑定。Game 可以使用独立的最小 Game SDK。[本地构建和自动化命令](Docs/DevelopmentWorkflow.zh-CN.md#本地构建)

UBT 在所属模块内编译生成的宿主代码，游戏 SDK 的共享 Runtime 模块编译 Client 实现。[Development 与 Release Validation](Docs/DevelopmentWorkflow.zh-CN.md)

## 从开发分支获取 ModRuntime

切换到目标分支并运行 Setup，再从仓库根目录执行导出脚本。

| 构建主机 | 导出命令 |
| --- | --- |
| Windows | `.\Scripts\GetDevelopmentPlugin.bat` |
| Linux 和 macOS | `sh Scripts/GetDevelopmentPlugin.sh` |

脚本将插件源码、四个工具、libclang 及其资源头文件导出到 `Dist/ModRuntime`。请在这些工具实际运行的操作系统和架构上执行。源码安装缺少工具时，构建步骤会利用可用的 CMake 和原生工具链准备工具。[游戏接入示例](Test/ZeroConfigHost/README.md)

## 接入游戏侧导出

MHT 自动发现工程 `Source` 下的模块。可选的 `<项目名>.modexport` 支持按插件名或描述符路径选择插件，并支持全局及插件级模块排除。可选的 `Config/DefaultGameMod.ini` 通过 UE 配置层级覆盖各候选值列表。[模块选择](UnrealModFramework/Plugins/ModRuntime/Source/ModRuntimeUht/README.zh-CN.md#模块选择)

### 导出 C++ Hook

在具备 World 类型身份的成员函数声明前标注 `MOD_EXPORT_HOOK()`，并在对应的 `.cpp` 文件中提供类外定义。示例同时通过 `BlueprintCallable` 向蓝图暴露该成员。

```cpp
MOD_EXPORT_HOOK()
UFUNCTION(BlueprintCallable, Category = "Character|Health")
EXPORTTEST_API float ChangeHealth(float Delta);
```

在 `ExportTest` 中，该声明根据配置的 World 类型 ID 与成员名生成 `hook/game.character/change-health`，C++ 与蓝图调用共用同一分发入口。具备相应授权的模组可在 `Pre` 阶段修改入参或取消调用，在 `On` 阶段替换原函数实现，并在 `Post` 阶段观察返回结果。

在宏中传入 `NoPre`、`NoOn` 或 `NoPost` 可关闭对应阶段。例如，`MOD_EXPORT_HOOK(NoOn)` 会在 `Pre` 放行后直接执行原函数；若同时传入全部三个标记，构建会直接编译原函数并从 SDK 中移除该 Hook。重命名成员时，可通过 `CompatibleNames = ("ChangeHealth")` 列出曾用名——只要函数签名与阶段策略保持兼容，旧 ID 便会保留原有契约和授权。[Hook 契约与载荷](UnrealModFramework/Plugins/ModRuntime/Tools/ModHeaderTool/README.zh-CN.md#world-扩展产物)

### API 与 Event 的导出字段

字段名与候选值均区分大小写。[ModExportMetadataSchema.h](UnrealModFramework/Plugins/ModRuntime/Source/Runtime/ExportMetadata/Public/ModExportMetadataSchema.h)

| 宏 | 必填字段 | 可选字段 |
| --- | --- | --- |
| API 与 Event 共用 | — | `ExportVersion`（默认 `"1.0.0"`）、`DisplayName`、`Description` |
| `MOD_EXPORT_API` | 所属类型的生命周期不明确时填写 `Scope` | `Thread`（`GameThread`）、`FailureRule`（`ReturnError`）、`FailureReturn`、`Permissions`、`FullView`、`CompatibleNames` |
| `MOD_EXPORT_EVENT` | — | `SourceScope`（`World`）、`PublishRule`（`Immediate`）、`PayloadType`、`ExportId`、`Permission`、`PublishPermission`、`UnsubscribeRule`、`Authority`（`Server`）、`HostEndpoint`、`HostCommitPayload` |

MHT 会按所选构建目标校验活动声明。`HostCommitPayload` 为当前生成器的保留字段，使用时须同时提供 `HostEndpoint`。World 作用域的 Hook 和 Event 均在游戏线程执行。[生成 Event 发布函数](UnrealModFramework/Plugins/ModRuntime/Tools/ModHeaderTool/README.zh-CN.md#生成-c-event-发布函数)

## 构建并加载模组

将套件的制作插件安装到 Mod 工程。**Mod → 打包 Mod…** 会采用发行套件中的基础发行信息和 SDK 契约。正式发行时，通过 MBT 构建实际 Game 目标，执行 UE 发行 Cook 和 Stage，再将链接回执与实际 Asset Registry 交给 MDT。[SDK 与发行命令](UnrealModFramework/Plugins/ModRuntime/Tools/ModSDKTool/README.zh-CN.md)

将 `.mod` 放到游戏可执行文件同级的 `Mods/` 目录。World Subsystem 在所属 World 内按具体类型解析。单机 World 在开始玩法后的第一次 Tick 自动准备扩展，游戏仍可通过现有接口提前完成准备。Actor 与 Component 的选择、多人准入、存档迁移和原生模组信任继续由游戏决定。[加载器配置](Docs/CodingStandards/Modules.zh-CN.md#模组加载器)

## 仓库结构

| 路径 | 内容 |
| --- | --- |
| [UnrealModFrameworkDev.uproject](UnrealModFramework/UnrealModFrameworkDev.uproject) | 开发宿主工程与 `ExportTest` 接入样例 |
| [ModRuntime](UnrealModFramework/Plugins/ModRuntime/) | 游戏运行时、Editor 导出模块、UHT 适配层与独立工具 |
| [TestMod](ExampleMods/TestMod/TestMod.uproject) | 独立作者工程，包含角色预览及原生与蓝图生命周期回调 |
| [技术设计](Docs/UnrealModFramework_设计文档.md) | 总体架构与分目标发布要求 |
| [调用性能基准](Test/Performance/ue-call-benchmark.md) | 独立 UE 调用测量结果和[复现步骤](Docs/DevelopmentWorkflow.zh-CN.md#运行调用性能基准) |

`Binaries`、`Intermediate`、`Saved` 和 `Dist` 目录存放生成产物。

## 独立工具文档

| 工具 | 职责 |
| --- | --- |
| [ModHeaderTool（MHT）](UnrealModFramework/Plugins/ModRuntime/Tools/ModHeaderTool/README.zh-CN.md) | 扫描声明，生成宿主连接代码、公开契约与原生 ABI 产物 |
| [ModBuildTool（MBT）](UnrealModFramework/Plugins/ModRuntime/Tools/ModBuildTool/README.zh-CN.md) | 驱动 UE 构建使用生成的 Hook 源码，校验静态库与最终链接产物 |
| [ModSourceTool（MST）](UnrealModFramework/Plugins/ModRuntime/Tools/ModSourceTool/src/Cli/CommandLine.cpp) | 改写 Hook 源码副本、分析失败返回与异常，并生成宿主链接头 |
| [ModSDKTool（MDT）](UnrealModFramework/Plugins/ModRuntime/Tools/ModSDKTool/README.zh-CN.md) | 规划、构建与检查 SDK，并单独构建制作插件 |

## 参与贡献

请参照[贡献指南](CONTRIBUTING.zh-CN.md)、[Issue 表单](https://github.com/Nelaric/UnrealModFramework/issues/new/choose)与 [PR 模板](.github/pull_request_template.md)准备主题集中的改动。[开发流程](Docs/DevelopmentWorkflow.zh-CN.md)说明了本地检查、可信 PR 编译以及文档发布方式。

## API 文档

站点由 Doxygen 生成，包含 API 入口页、公开头文件和编码规范。[UnrealModFramework API](https://docs.nelaric.com/UnrealModFramework/API/) · [仓库 API 入口](Docs/API/README.zh-CN.md)

设置 `API_PAGES_ENABLED=true` 后，推送到 `main` 会触发 API Pages 工作流发布。[发布配置](Docs/Hosting/README.zh-CN.md)

## Star History

<a href="https://www.star-history.com/?repos=Nelaric%2FUnrealModFramework&type=date&legend=top-left">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/chart?repos=Nelaric/UnrealModFramework&type=date&theme=dark&legend=top-left" />
    <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/chart?repos=Nelaric/UnrealModFramework&type=date&legend=top-left" />
    <img alt="Star History Chart" src="https://api.star-history.com/chart?repos=Nelaric/UnrealModFramework&type=date&legend=top-left" />
  </picture>
</a>

## 许可证

除非另有说明，项目原创内容均采用 [MIT 许可证](LICENSE)。Unreal Engine 及第三方内容各自保留其许可条款，归属说明见 [NOTICE.md](NOTICE.md)。

## 致谢

感谢所有为 UnrealModFramework 做出贡献的开发者，感谢 Epic Games 提供 Unreal Engine。
