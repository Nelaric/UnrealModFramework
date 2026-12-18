<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Compatibility.md) | 简体中文

# 兼容性与限制

[文档首页](README.zh-CN.md) · [迁移](Migration.zh-CN.md) · [游戏发行](Reference/Tools.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

[插件描述文件](../UnrealPlugins/ModFramework/ModFramework.uplugin)将当前代码标为 **1.0.0-beta.1**。查阅已安装版本时，在 GitHub 分支选择器中切换到发行版对应的 [Git 标签](https://github.com/Nelaric/UnrealModFramework/tags)，使用该修订的 README、文档和 SDK。在线 API 站点与 `main` 可能描述更新行为。仅凭描述文件中的版本无法确定公开发行情况。

## 如何理解矩阵

**官方支持**以对应发行版或游戏方的明确承诺为准。**目标支持**表示实现中存在该构建路径。**已验证**要求该确切组合有实际结果记录。**实验性**以发布方的明确标注为准。缺少结果依据时视为**未验证**。下文的**不支持**指明确的实现限制。列出的 CI 作业只说明已配置的范围。

## 引擎与开发宿主

| 环境 | 状态与要求 |
| --- | --- |
| UE 5.6.1 | 开发与 [CI 基线](../Scripts/CI/common.py)。作者插件须匹配 Editor 平台、架构和 BuildId。 |
| 更高 UE 版本 | 属于项目目标，升级后逐版重建和验收。此处不承诺更早引擎版本的支持。 |
| Windows x64、Linux x64、macOS ARM64 | 有[宿主打包定义](../Scripts/CD/dependencies.py)与 Editor 作业配置。发行时选用相应宿主压缩包。 |
| macOS x64 | 有源码工具链和游戏目标。当前发行打包矩阵未配置独立预构建宿主。 |
| Android 与 iOS/iPadOS | 游戏目标。使用匹配的桌面编辑器制作，iOS 在 Mac 上 Cook。 |

## 游戏目标

[目标表](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModPackageTargets.inl)及[移动端条目](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModContentTargets.inl)定义以下 `cookTarget` 字面值。末列来自[工作流定义](../.github/workflows/check.yml)。各行均不代表已通过构建或真机验证。

| 游戏目标 | `cookTarget` | UE Cook 平台 | CI 已配置范围 |
| --- | --- | --- | --- |
| Windows x64 | `Win64/x64` | `Windows` | Editor, Game |
| Linux x64 | `Linux/x64` | `Linux` | Editor, Game |
| macOS Intel | `Mac/x64` | `Mac` | 无独立作业 |
| macOS Apple Silicon | `Mac/arm64` | `Mac` | Editor, Game |
| Android ARM64 | `Android/arm64` | `Android_ASTC` | Game |
| iOS / iPadOS ARM64 | `IOS/arm64` | `IOS` | iOS 未签名构建和 Cook |

表外架构，包括 Windows/Linux ARM64 游戏目标及 iOS 模拟器，均不在当前游戏包支持路径内。编译器压缩包名和测试夹具名不能扩展运行时矩阵。

## 执行与内容

| 组合 | 契约或限制 |
| --- | --- |
| Editor / PIE | 未 Cook 的 Editor 需要 Windows 且开启 **Allow Cooked Content in the Editor** 才能挂载 Cooked Mod。须匹配实际容器后端。此限制针对 Cooked 内容。 |
| Development / Shipping | 发行工具接受这两种配置中通过验证的 Game 链接回执。须分别验收暂存游戏，包括渲染、退出、平台规则及日志可用性。 |
| 纯 WASM | 一份 wasm32 载荷，无 `target`，无需 Cook。要求兼容的游戏、API 及 WASM 后端，无法回退到客体原生库。 |
| 资产 / 蓝图 | 每个归档一个 Cook 目标。需要批准确切归档及匹配的 UE 内容。蓝图行为还需要匹配的宿主类。 |
| 混合 | 同时满足两类条件。Cook 目标不符时，整包在执行 WASM 前被拒绝。 |
| Pak / IoStore | 两条路径都需要 Pak 支持。IoStore 还要求启用实际 IoStore 后端。仅有 Editor 松散文件后端不够。Mod 容器使用未加密内容。 |

## 版本之间的关系

1. **框架**的宿主工具、运行时、生成模板和 SDK 应使用兼容修订。当前格式包括 UMFMOD v7、WASM 协议 v1、扩展声明 v3 和打包请求 v0，各自独立演进。
2. **游戏**的安装工程、宿主元数据与包须具有一致的 `gameProjectId`。使用持久 `ProjectID`，无有效 ID 时回退为小写工程名。工程版本缺失或无效时可能回退到 SDK 版本。已发布的发行元数据使用发行注册表的版本目录。
3. **SDK** 默认要求 `baseReleaseVersion` 和 `sdkVersion` 精确匹配。发行方可用范围代替这两项比较，游戏 ID 和操作签名仍需匹配。Cooked 包还需匹配平台、架构、Cook 平台、精确到补丁号的 UE 版本和后端。[加载器判定](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Private/ModArchiveRelease.cpp)
4. **Mod** 保留 GUID，修订变化时发布新版本。依赖包含下界、不含上界。等价平台构建可共用 Mod 版本，但 SHA-256 摘要可能不同。联机等价与存档迁移需要游戏显式定义策略。
