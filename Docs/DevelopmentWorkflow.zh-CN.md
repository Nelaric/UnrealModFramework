<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](DevelopmentWorkflow.md) | 简体中文

# 开发与 CI 流程

## 本地构建

使用 Unreal Engine 5.6.1 和本机 C++20 工具链。在仓库根目录运行 Setup，构建四个原生工具并准备 libclang。 [Setup 环境要求](../README.zh-CN.md#构建仓库工具)

```powershell
.\Setup.bat
$engine = "C:/Program Files/Epic Games/UE_5.6"
python Setup/ConfigureTestSuite.py
$project = (Resolve-Path "TestSuite/TestSuite.uproject").Path
$build = Join-Path $engine "Engine/Build/BatchFiles/Build.bat"
& $build TestSuiteEditor Win64 Development "-Project=$project"
& $build TestSuite Win64 Development "-Project=$project"
```

Linux 和 macOS 上先运行 `sh Setup.sh` 和 `python3 Setup/ConfigureTestSuite.py`，然后运行引擎的 `Engine/Build/BatchFiles/Linux/Build.sh` 或 `Engine/Build/BatchFiles/Mac/Build.sh`，平台分别为 `Linux` 和 `Mac`。Linux ARM64 使用 `LinuxArm64`，Windows ARM64 传入 `-Architecture=arm64`。

配置脚本将当前检出的插件打包并安装到 `TestSuite/Plugins/ModRuntime`。更新插件或其工具后，重新构建工具并运行脚本。插件安装和 UHT 导出器注册均使用 UE 的标准工程插件布局。

构建 `TestSuiteEditor` 后可在 Editor 中直接打开工程。 [TestSuite.uproject](../TestSuite/TestSuite.uproject) · [ModRuntime.uplugin](../ModRuntime/ModRuntime.uplugin)

TestSuite 的 Game 和 Editor Target 均编译同样的九个 Runtime 模块，主游戏模块由 `Infrastructure` 注册。 [模块职责](CodingStandards/Modules.zh-CN.md#testsuite)

正式游戏将分发包安装至 `<游戏工程>/Plugins/ModRuntime/`。游戏声明导出后使用 MBT 的 `build-project-host` 构建。导出器和制作 SDK 的生产流程见工具指南。 [MBT 指南](../ModRuntime/Tools/ModBuildTool/README.zh-CN.md) · [MDT 指南](../ModRuntime/Tools/ModSDKTool/README.zh-CN.md)

## Development CI

面向 `main` 的 PR 自动触发 [Development CI](../.github/workflows/development.yml)。**Code Quality** 对选定的合并提交检查命名、格式、文本编码、版权、仓库配置和 API 文档。**Native Tools** 在 Linux x86_64 构建四个工具，并验证可移植元数据及多种二进制格式的原生 Hook。公开的 [Quality 工作流](../.github/workflows/quality.yml) 也执行命名、格式和 API 文档检查。

获授权的引擎任务安装锁定的 UE 5.6.1 SDK，将分发插件安装到 TestSuite，再构建指定 Target。每个任务检查 UHT 清单中是否注册了 ModRuntime 导出器。Editor 在 Windows x86_64、Linux x86_64 和 macOS x86_64、ARM64 上构建。Game 在 Windows、Linux、macOS 的两种架构上构建。Game 任务检查 UBT Target 回执，并通过 MBT 校验链接后可执行文件的架构。

**Development Result** 要求适用的任务组全部成功，并复核所选合并提交仍对应当前 PR 和 `main`。 [main 分支规则](../.github/rulesets/protect-main.json)

### 配置引擎任务

将 `development-engine` 环境配置为接受 PR 合并 ref 及指向确切 SHA 的部署请求。在该环境中配置仅对 `Nelaric/UMFCI` 有读取权限的 `UMFCI_READ_TOKEN`。将工作流的 `UMFCI_RELEASE_TAG` 设为包含十个 SDK Target 的不可变 UMFCI 正式发布版本。工作流使用该发布版的安装器、包索引及 .NET SDK 配置。

### 为 Fork 请求完整验证

审查 GitHub 生成的确切合并提交及该提交中的工作流和构建脚本。使用具有 Maintain 或 Admin 权限的账号登录 GitHub CLI，从受信任的检出目录执行以下命令。

```text
python Scripts/CI/approve_development.py <PR 编号> <已审查的合并 SHA>
```

命令核对已审查的 SHA 与当前 PR head 和 `main`，随后发出运行请求。使用 **Re-run all jobs** 可以重新验证同一候选提交。合并 SHA 变更后，先审查新候选提交再发出请求。

## 仓库检查与文档

请求审查前执行 [本地检查](CodingStandards/BuildAndReview.zh-CN.md#本地检查)。检查失败时，在对应的 GitHub Actions 任务中查看日志。

启用 [API Pages](Hosting/README.zh-CN.md) 后，推送至 `main` 会发布生成的 API 文档。 [贡献指南](../CONTRIBUTING.zh-CN.md)
