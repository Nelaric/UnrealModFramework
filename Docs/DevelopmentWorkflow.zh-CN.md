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

Linux 和 macOS 上先运行 `sh Setup.sh` 和 `python3 Setup/ConfigureTestSuite.py`，然后运行引擎的 `Engine/Build/BatchFiles/Linux/Build.sh` 或 `Engine/Build/BatchFiles/Mac/Build.sh`，平台分别为 `Linux` 和 `Mac`。Linux ARM64 使用 `LinuxArm64`，构建 ARM64 目标时传入 `-Architecture=arm64`。

配置脚本将当前检出的插件打包并安装到 `TestSuite/Plugins/ModRuntime`。更新插件或其工具后，重新构建工具并运行脚本。插件安装和 UHT 导出器注册均使用 UE 的标准工程插件布局。

构建 `TestSuiteEditor` 后可在 Editor 中直接打开工程。 [TestSuite.uproject](../TestSuite/TestSuite.uproject) · [ModRuntime.uplugin](../ModRuntime/ModRuntime.uplugin)

TestSuite 的 Game 和 Editor Target 均编译同样的九个 Runtime 模块，主游戏模块由 `Infrastructure` 注册。 [模块职责](CodingStandards/Modules.zh-CN.md#testsuite)

正式游戏将分发包安装至 `<游戏工程>/Plugins/ModRuntime/`。游戏声明导出后使用 MBT 的 `build-project-host` 构建。导出器和制作 SDK 的生产流程见工具指南。 [MBT 指南](../ModRuntime/Tools/ModBuildTool/README.zh-CN.md) · [MDT 指南](../ModRuntime/Tools/ModSDKTool/README.zh-CN.md)

## 运行 TestSuite

构建目标后运行对应的入口。两个入口均以自身文件路径定位 TestSuite，调用时无需传入参数。

```sh
python TestSuite/RunEditorTest.py
python TestSuite/RunGameTest.py
```

运行器从七个测试模块发现测试。每个 Python 文件对应一个用例，目标执行 `Common` 和自身分类下的 `TestScripts`，并按 Test ID 排序。每个测试使用当前 Python 解释器和独立的临时工作目录。通过 `UMF_TEST_TARGET` 获取目标类型，通过 `UMF_TESTSUITE_ROOT` 定位工程目录。CI 还会提供本机构建使用的 `UMF_SDK`、`UMF_UBT_PLATFORM`、`UMF_UBT_ARCHITECTURE` 和 `UMF_CONFIGURATION`。 [测试模块目录](CodingStandards/Modules.zh-CN.md#testsuite)

用例成功时返回 0。对于预期失败用例，先核对具体失败原因，再返回 0。每个用例最多运行五分钟，运行器记录用例耗时，失败时附上标准输出和标准错误的诊断摘录。单个用例失败后继续运行其他用例，发现或执行失败时入口最终返回非零。当前两种测试集合均为空，入口输出 `Total: 0` 并返回 0。

## Development CI

面向 `main` 的 PR 自动触发 [Development CI](../.github/workflows/development.yml)。**Code Quality** 对选定的合并提交检查命名、格式、编码、版权、API 文档、仓库配置、工作流语法及 Python 语法。它还验证 TestSuite 的固定目录结构和两个入口的空集合行为。

**Native Tools**、四个 Editor Job 和六个 Game Job 均在 **Code Quality** 通过后并行执行。**Native Tools** 是公开检查，在 Linux x86_64 上构建四个工具及公共库，并验证源码分析、Hook、Metadata Bundle 和 SDK 规划。

获授权的引擎 Job 分别安装锁定的 UE 5.6.1 SDK，运行 Setup 和 `ConfigureTestSuite.py`，再在同一 Runner 上通过 UBT 构建一个 Development Target。Editor 覆盖 Windows x86_64、Linux x86_64 以及 macOS x86_64 和 ARM64。Game 覆盖 Windows、Linux 和 macOS 的两种架构。每个 Job 检查 UBT 回执、链接产物及 UHT 导出器注册。Game 还检查 Editor 依赖隔离，在生成宿主绑定时验证 Host Link Receipt。最后运行该目标的 Python 入口，并采用其退出码判定测试结果。

**Development Result** 要求全部 12 个上游 Job 成功，并复核候选合并提交、PR Head 与 `main` 的 Base Commit。汇总记录各 Job 耗时和关键路径。引擎 Job 被跳过时，整体结果为失败。仓库中的 [`main` 分支规则](../.github/rulesets/protect-main.json) 要求 **Code Quality** 和 **Development Result** 通过。获授权的 Development CI 完整通过后，再同步线上规则并移除独立的 Quality 工作流。

### 配置引擎任务

将 `development-engine` 环境配置为接受 PR 合并 ref 及指向确切 SHA 的部署请求。在该环境中配置仅对 `Nelaric/UMFCI` 有读取权限的 `UMFCI_READ_TOKEN`。工作流锁定不可变的 `v1.0.1` 发布版，并为十个 SDK Target 使用该版本的安装器、包索引和 .NET SDK 配置。

### 为 Fork 请求完整验证

审查 GitHub 生成的确切合并提交及该提交中的工作流和构建脚本。使用具有 Maintain 或 Admin 权限的账号登录 GitHub CLI，从受信任的检出目录执行以下命令。

```text
python Scripts/CI/approve_development.py <PR 编号> <已审查的合并 SHA>
```

命令核对已审查的 SHA 与当前 PR head 和 `main`，随后发出运行请求。使用 **Re-run all jobs** 可以重新验证同一候选提交。合并 SHA 变更后，先审查新候选提交再发出请求。

## 仓库检查与文档

请求审查前执行 [本地检查](CodingStandards/BuildAndReview.zh-CN.md#本地检查)。检查失败时，在对应的 GitHub Actions 任务中查看日志。

启用 [API Pages](Hosting/README.zh-CN.md) 后，推送至 `main` 会发布生成的 API 文档。 [贡献指南](../CONTRIBUTING.zh-CN.md)
