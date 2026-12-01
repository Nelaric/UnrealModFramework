<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](DevelopmentWorkflow.zh-CN.md)

# Development and CI Workflow

## Build locally

Use Unreal Engine 5.6.1 and a native C++20 toolchain. Run Setup from the repository root to build the four tools and prepare libclang. [Setup requirements](../README.md#build-the-repositorys-tools)

```powershell
.\Setup.bat
$engine = "C:/Program Files/Epic Games/UE_5.6"
python Setup/ConfigureTestSuite.py
$project = (Resolve-Path "TestSuite/TestSuite.uproject").Path
$build = Join-Path $engine "Engine/Build/BatchFiles/Build.bat"
& $build TestSuiteEditor Win64 Development "-Project=$project"
& $build TestSuite Win64 Development "-Project=$project"
```

On Linux and macOS, run `sh Setup.sh` and `python3 Setup/ConfigureTestSuite.py`. Then use the engine's `Engine/Build/BatchFiles/Linux/Build.sh` or `Engine/Build/BatchFiles/Mac/Build.sh` with platform `Linux` or `Mac`. Linux ARM64 uses `LinuxArm64`. Pass `-Architecture=arm64` for an ARM64 build.

The configuration script packages the checkout and installs the plugin under `TestSuite/Plugins/ModRuntime`. Rebuild the tools and rerun the script after updating the plugin or its tools. The installation and UHT registration use the standard project plugin layout.

Open the project directly in the Editor after building `TestSuiteEditor`. [TestSuite.uproject](../TestSuite/TestSuite.uproject) · [ModRuntime.uplugin](../ModRuntime/ModRuntime.uplugin)

The TestSuite Game and Editor targets compile the same nine Runtime modules. `Infrastructure` registers the primary game module. [Module responsibilities](CodingStandards/Modules.md#testsuite)

For a product game, install the distributed plugin in `<game>/Plugins/ModRuntime/`. Run MBT's `build-project-host` once the game declares exports. The exporter and the authoring SDK use the production workflows in their tool guides. [MBT guide](../ModRuntime/Tools/ModBuildTool/README.md) · [MDT guide](../ModRuntime/Tools/ModSDKTool/README.md)

## Run TestSuite

Run the entry point for the target you built. Each script takes zero arguments and locates TestSuite from its own path.

```sh
python TestSuite/RunEditorTest.py
python TestSuite/RunGameTest.py
```

The runner discovers one test per Python file in the seven test modules. It runs `Common` and the selected target's `TestScripts` trees in Test ID order. Each test runs with the current Python interpreter and its own temporary working directory. Use `UMF_TEST_TARGET` for the target type and `UMF_TESTSUITE_ROOT` for the project directory. CI also supplies `UMF_SDK`, `UMF_UBT_PLATFORM`, `UMF_UBT_ARCHITECTURE`, and `UMF_CONFIGURATION` from the local build. [Test module layout](CodingStandards/Modules.md#testsuite)

Exit with zero for a pass. For an expected failure, check the specific failure reason before returning zero. The runner allows five minutes per test, prints the elapsed time for each result, and includes stdout and stderr excerpts for failures. It continues through individual failures and returns a nonzero exit status if discovery or any test fails. The current collections are empty, so both entry points print `Total: 0` and return zero.

## Development CI

[Development CI](../.github/workflows/development.yml) starts automatically for PRs to `main`. **Code Quality** checks the selected merge commit for naming, formatting, encoding, copyright, API documentation, repository configuration, workflow syntax, and Python syntax. It validates the fixed TestSuite layout and checks both entry points with an empty test collection.

**Native Tools**, four Editor jobs, and six Game jobs run in parallel after **Code Quality**. **Native Tools** is a public check. It builds the four tools and their common library on Linux x86_64, then checks source analysis, Hooks, Metadata Bundles, and SDK planning.

Each authorized engine job installs its own pinned UE 5.6.1 SDK, runs Setup and `ConfigureTestSuite.py`, and builds one Development target with UBT. Editor jobs run on Windows x86_64, Linux x86_64, and macOS x86_64 and ARM64. Game jobs cover Windows, Linux, and macOS on both architectures. Each job checks the UBT receipt, linked build products, and UHT exporter registration. Game also checks editor dependency isolation and verifies a host link receipt when host bindings are generated. Then each job runs its target's Python entry point and uses its exit code.

**Development Result** requires success from all 12 upstream jobs and rechecks the exact merge commit, PR head, and `main` base. It reports job durations and the critical path. A skipped engine job leaves the overall result failed. The repository [main ruleset](../.github/rulesets/protect-main.json) requires **Code Quality** and **Development Result**. Apply it on GitHub and retire the separate Quality workflow after a full authorized Development CI run succeeds.

### Configure engine jobs

Configure the `development-engine` environment to accept PR merge refs and deployments for an exact SHA. Store `UMFCI_READ_TOKEN` there as a secret with read access to `Nelaric/UMFCI` only. The workflow pins the immutable `v1.0.1` release and uses its installer, package index, and .NET SDK configuration for the ten SDK targets.

### Request full validation for a fork

Review the exact GitHub merge commit and its workflow and build scripts. From a trusted checkout, sign in to GitHub CLI with repository Maintain or Admin access and run:

```text
python Scripts/CI/approve_development.py <PR-number> <reviewed-merge-SHA>
```

The command checks that the reviewed SHA matches the current PR head and `main` before requesting the run. Use **Re-run all jobs** to repeat validation of the same candidate. Review the new candidate before requesting a run after the merge SHA changes.

## Repository checks and documentation

Run the [local checks](CodingStandards/BuildAndReview.md#local-checks) before requesting review. Open the failed GitHub Actions job for logs when a check fails.

When [API Pages](Hosting/README.md) is enabled, pushes to `main` publish the generated documentation. [Contribution guide](../CONTRIBUTING.md)
