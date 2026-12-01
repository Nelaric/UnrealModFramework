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

On Linux and macOS, run `sh Setup.sh` and `python3 Setup/ConfigureTestSuite.py`. Then use the engine's `Engine/Build/BatchFiles/Linux/Build.sh` or `Engine/Build/BatchFiles/Mac/Build.sh` with platform `Linux` or `Mac`. Linux ARM64 uses `LinuxArm64`. Pass `-Architecture=arm64` for Windows ARM64.

The configuration script packages the checkout and installs the plugin under `TestSuite/Plugins/ModRuntime`. Rebuild the tools and rerun the script after updating the plugin or its tools. The installation and UHT registration use the standard project plugin layout.

Open the project directly in the Editor after building `TestSuiteEditor`. [TestSuite.uproject](../TestSuite/TestSuite.uproject) · [ModRuntime.uplugin](../ModRuntime/ModRuntime.uplugin)

The TestSuite Game and Editor targets compile the same nine Runtime modules. `Infrastructure` registers the primary game module. [Module responsibilities](CodingStandards/Modules.md#testsuite)

For a product game, install the distributed plugin in `<game>/Plugins/ModRuntime/`. Run MBT's `build-project-host` once the game declares exports. The exporter and the authoring SDK use the production workflows in their tool guides. [MBT guide](../ModRuntime/Tools/ModBuildTool/README.md) · [MDT guide](../ModRuntime/Tools/ModSDKTool/README.md)

## Development CI

[Development CI](../.github/workflows/development.yml) starts automatically for PRs to `main`. **Code Quality** checks the selected merge commit for naming, formatting, text encoding, copyright, repository configuration, and API documentation. **Native Tools** builds the four tools on Linux x86_64 and verifies portable metadata and native Hooks across binary formats. The public [Quality workflow](../.github/workflows/quality.yml) also runs the naming, formatting, and API documentation checks.

Authorized engine jobs install the pinned UE 5.6.1 SDK, install the packaged plugin into TestSuite, and build the selected target. Each job checks the UHT manifest for the registered ModRuntime exporter. Editor builds run on Windows x86_64, Linux x86_64, and macOS x86_64 and ARM64. Game builds cover Windows, Linux, and macOS on both architectures. The Game job checks the UBT target receipt and uses MBT to verify the architecture of the linked executable.

**Development Result** requires all applicable job groups to succeed and rechecks that the selected merge commit still matches the PR and `main`. The [main ruleset](../.github/rulesets/protect-main.json) uses the Quality and Development workflow status checks.

### Configure engine jobs

Configure the `development-engine` environment to accept PR merge refs and deployments for an exact SHA. Store `UMFCI_READ_TOKEN` there as a secret with read access to `Nelaric/UMFCI` only. Set `UMFCI_RELEASE_TAG` in the workflow to the published immutable UMFCI release containing the ten SDK targets. The workflow uses that release's installer, package index, and .NET SDK configuration.

### Request full validation for a fork

Review the exact GitHub merge commit and its workflow and build scripts. From a trusted checkout, sign in to GitHub CLI with repository Maintain or Admin access and run:

```text
python Scripts/CI/approve_development.py <PR-number> <reviewed-merge-SHA>
```

The command checks that the reviewed SHA matches the current PR head and `main` before requesting the run. Use **Re-run all jobs** to repeat validation of the same candidate. Review the new candidate before requesting a run after the merge SHA changes.

## Repository checks and documentation

Run the [local checks](CodingStandards/BuildAndReview.md#local-checks) before requesting review. Open the failed GitHub Actions job for logs when a check fails.

When [API Pages](Hosting/README.md) is enabled, pushes to `main` publish the generated documentation. [Contribution guide](../CONTRIBUTING.md)
