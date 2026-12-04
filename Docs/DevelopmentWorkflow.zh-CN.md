<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](DevelopmentWorkflow.md) | 简体中文

# 开发流程

## 工具准备

使用 Python 3.12、UE 5.6.1 开发基线及适合构建机器的 C++20 工具链。

| 构建平台 | 原生工具链 | 从仓库根目录运行 |
| --- | --- | --- |
| Windows | MSVC 和 Windows SDK | `.\Setup.bat` |
| Linux | GNU C++ | `sh Setup.sh` |
| macOS | Xcode 或命令行工具中的 AppleClang | `sh Setup.sh` |

Setup 使用 CMake 3.20 或更高版本，按需下载和校验依赖。首次下载需要网络。它准备匹配的 libclang 和资源头，并在 `ModRuntime/Tools/build/<工具>/` 下构建四个 Release 可执行文件。 [CMake 包版本](../Setup/CMakePackages.txt) · [libclang 包版本](../ModRuntime/Tools/LibClangPackages.txt)

## 构建 TestSuite

完成 Setup 后运行 `python Setup/ConfigureTestSuite.py`，将当前发行物安装到 `TestSuite/Plugins/ModRuntime`。修改插件或原生可执行文件后重新运行。脚本会保护已存在的手工安装。使用匹配发行版的 UE 构建脚本。以下示例使用本地 Windows x64 引擎。

~~~powershell
$engine = "C:/Program Files/Epic Games/UE_5.6"
$project = (Resolve-Path "TestSuite/TestSuite.uproject").Path
$build = Join-Path $engine "Engine/Build/BatchFiles/Build.bat"
& $build TestSuiteEditor Win64 Development "-Project=$project" -Architecture=x64
& $build TestSuite Win64 Development "-Project=$project" -Architecture=x64
~~~

Linux 或 Mac 使用引擎的 `Engine/Build/BatchFiles/Linux/Build.sh` 或 `Engine/Build/BatchFiles/Mac/Build.sh`。指定对应的 UE 平台和架构。Linux ARM64 使用 `LinuxArm64`。构建含导出的产品游戏时，按[宿主构建流程](GameIntegration.zh-CN.md#构建宿主)操作。

## 运行 TestSuite

从仓库根目录运行待测目标的入口。将 `UMF_SDK` 设置为包含 `Engine/` 的 UE 安装根目录。Windows 也可按工程的引擎关联发现安装。需要非默认原生构建组合时，使用 `UMF_UBT_PLATFORM`、`UMF_UBT_ARCHITECTURE` 和 `UMF_CONFIGURATION`。

~~~sh
python TestSuite/RunEditorTest.py
python TestSuite/RunGameTest.py
~~~

入口无需参数，会准备所选用例需要的输入。用例失败、发现错误或用例未能运行均产生非零退出状态。根据报告的用例 ID 和诊断区分。将新增用例的 Python 入口放入对应测试模块下的 `Common/TestScripts/`、`Editor/TestScripts/` 或 `Game/TestScripts/`。`Common` 在两个目标中运行。用例 ID 由模块、分类和相对路径组成。共享辅助代码放入 TestSuite 的 `Common` 或 `Infrastructure`，作者夹具源码放在 `TestSuite/TestMods/Source/`。断言可观察的结果或确切的拒绝原因。

### Game 夹具

Game 包用例需要匹配的 Cooked Game Stage 及 ModA、ModB、ModC 的真实签名包。使用 [UMFCITestMod](https://github.com/Nelaric/UMFCITestMod/releases) 的[锁定发行版本](../.github/test-mod-release.json)。仓库提供的[发行安装器](../Scripts/CI/test_mod_release.py)校验清单、目标和摘要。下例从仓库根目录将 Win64 x64 夹具安装到尚不存在的目录。

~~~text
python -c "import json, sys; from pathlib import Path; sys.path.insert(0, str(Path('Scripts/CI').resolve())); from test_mod_release import install_release; install_release(json.loads(Path('.github/test-mod-release.json').read_text(encoding='utf-8')), 'windows-x64', Path('TestSuite/TestMods/Packages/Pak'))"
~~~

默认夹具根目录为 `TestSuite/TestMods/Packages`。需要其他位置时，将 `UMF_TEST_PACKAGING_ROOT` 设置为 `Pak/` 的上级目录。在 `Pak/` 下保留 `Hosts/<UBT 平台>/<架构>/Stage/` 及其同级的 `AssetRegistry.bin`，并在 `PrebuiltMods/` 下放置三个签名包和对应的 `Assets.json`。锁定发行提供 Windows 和 Linux Development Pak 夹具。按[发行方流程](ModPackaging.zh-CN.md)生成替代夹具。Editor 测试、预构建 Game 夹具和新的生产打包运行分别提供不同的覆盖。

## 本地检查

使用 [Development CI](../.github/workflows/development.yml)、[.NET 工具清单](../.config/dotnet-tools.json)和 [Ruff](../ruff.toml) 锁定的工具版本。从仓库根目录执行与变更相关的检查。

~~~sh
python Scripts/check_text.py
dotnet tool restore
python Scripts/check_format.py
ruff check --config ruff.toml .
python -m unittest discover -s Scripts -p 'test_*.py'
~~~

修改公共头文件或 API 时，运行以下检查并重新生成参考文档。 [编码规范](CodingStandards.zh-CN.md#公共-api-与-doxygen)

~~~sh
python Scripts/check_public_docs.py
python Scripts/check_doxygen_style.py
~~~

## Development CI 与发行

[Development CI](../.github/workflows/development.yml) 对 PR 候选提交执行包含版权检查的 Code Quality，并构建原生工具。获授权的引擎作业在 Windows 和 Linux x64 上构建并测试 Editor，在 Windows 和 Linux x64、ARM64 上构建并测试 Game。匹配的 Editor 先发布校验过的前置产物，Game 作业再完成。macOS 作业暂停。Development Result 汇总确切候选提交的作业和用例结果。仓库内的 [main 规则集](../.github/rulesets/protect-main.json)要求 Code Quality 和 Development Result。

维护者将 `development-engine` 环境配置为允许已授权的 PR 合并引用和部署，`UMFCI_READ_TOKEN` 的读权限仅限私有引擎 SDK 发行仓库。对于 fork，先审查确切的合并候选、工作流和构建脚本，再从可信签出中使用已登录且具有 Maintain 或 Admin 权限的 GitHub CLI 请求该 SHA 的验证。候选变更后重新审查。

~~~text
python Scripts/CI/approve_development.py <PR-number> <reviewed-merge-SHA>
~~~

发行时记录已测试的平台、引擎、配置和结果。按照[发行方流程](ModPackaging.zh-CN.md)及[游戏发行验收要求](Architecture.zh-CN.md#未来设计与发行验收)验证暂存游戏和作者套件。

## API 文档

将锁定版本的 Doxygen 加入 `PATH`，在仓库根目录运行 `python Scripts/run_doxygen.py`，打开 `.tools/api-docs/html/index.html`。默认生成会将文档警告视为错误。[API Pages 工作流](../.github/workflows/pages.yml)使用发布模式，在 `API_PAGES_ENABLED=true` 时由推送至 `main` 或手动运行触发部署。

组织站点 `Nelaric/nelaric.github.io` 管理 `docs.nelaric.com`。本项目使用 GitHub Actions 作为 Pages 来源，沿用组织域名和仓库路径。项目端自定义域名留空。首次搭建组织站点时使用[组织 Pages 模板](../Setup/OrganizationPages/)，将 `docs` 指向 `nelaric.github.io`，域名验证后启用 HTTPS。 [已发布 API 地址](API/README.zh-CN.md)
