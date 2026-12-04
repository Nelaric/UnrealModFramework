<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](DevelopmentWorkflow.zh-CN.md)

# Development workflow

## Tool setup

Use Python 3.12, the UE 5.6.1 development baseline and a C++20 toolchain for the build computer.

| Build host | Native toolchain | From the repository root |
| --- | --- | --- |
| Windows | MSVC and Windows SDK | `.\Setup.bat` |
| Linux | GNU C++ | `sh Setup.sh` |
| macOS | AppleClang from Xcode or Command Line Tools | `sh Setup.sh` |

Setup uses CMake 3.20 or later and downloads verified dependencies when needed. The first download requires network access. It prepares the matching libclang and resource headers and builds the four Release executables under `ModRuntime/Tools/build/<tool>/`. [CMake package pin](../Setup/CMakePackages.txt) · [libclang package pins](../ModRuntime/Tools/LibClangPackages.txt)

## Build TestSuite

Run `python Setup/ConfigureTestSuite.py` after Setup. This installs the current distribution as `TestSuite/Plugins/ModRuntime`. Rerun after changing the plugin or native executables. The script protects an existing manually installed copy. Use the UE build script from the matching distribution. The following example uses a local Windows x64 engine.

~~~powershell
$engine = "C:/Program Files/Epic Games/UE_5.6"
$project = (Resolve-Path "TestSuite/TestSuite.uproject").Path
$build = Join-Path $engine "Engine/Build/BatchFiles/Build.bat"
& $build TestSuiteEditor Win64 Development "-Project=$project" -Architecture=x64
& $build TestSuite Win64 Development "-Project=$project" -Architecture=x64
~~~

On Linux or Mac use the engine's `Engine/Build/BatchFiles/Linux/Build.sh` or `Engine/Build/BatchFiles/Mac/Build.sh`. Use the corresponding UE platform and select the architecture. Linux on ARM64 uses `LinuxArm64`. For an exporting product game, use the [host build workflow](GameIntegration.md#build-the-host).

## Run TestSuite

Run the entry point for the target under test from the repository root. Set `UMF_SDK` to the UE installation root containing `Engine/`. Windows can also discover the installation using the project's Engine association. `UMF_UBT_PLATFORM`, `UMF_UBT_ARCHITECTURE` and `UMF_CONFIGURATION` select a non-default native build tuple when needed.

~~~sh
python TestSuite/RunEditorTest.py
python TestSuite/RunGameTest.py
~~~

The runners accept zero arguments and prepare the inputs required by the selected cases. A nonzero exit includes a failure, discovery error or a case that could not run. Read the reported case ID and diagnostics to distinguish them. Put each new case's Python entry point under the matching test module and `Common/TestScripts/`, `Editor/TestScripts/` or `Game/TestScripts/`. `Common` runs in both targets. The ID follows the module, classification and relative path. Keep shared helpers in TestSuite's `Common` or `Infrastructure`, and use `TestSuite/TestMods/Source/` for author fixture sources. Assert the observable result or exact rejection cause.

### Game fixtures

Game package cases require the matching cooked Game Stage and real signed ModA, ModB and ModC packages. Use the [pinned release](../.github/test-mod-release.json) from [UMFCITestMod](https://github.com/Nelaric/UMFCITestMod/releases). The checked-in [release installer](../Scripts/CI/test_mod_release.py) verifies the manifest, target and digests. For example, install the Win64 x64 fixture to a fresh directory from the repository root.

~~~text
python -c "import json, sys; from pathlib import Path; sys.path.insert(0, str(Path('Scripts/CI').resolve())); from test_mod_release import install_release; install_release(json.loads(Path('.github/test-mod-release.json').read_text(encoding='utf-8')), 'windows-x64', Path('TestSuite/TestMods/Packages/Pak'))"
~~~

The default fixture root is `TestSuite/TestMods/Packages`. Set `UMF_TEST_PACKAGING_ROOT` to a different parent of `Pak/` if needed. Under `Pak/`, keep `Hosts/<UBT-platform>/<architecture>/Stage/` and its sibling `AssetRegistry.bin`, plus `PrebuiltMods/` with the three signed packages and their `Assets.json`. The pin provides Windows and Linux Development Pak fixtures. Produce replacements with the [publisher pipeline](ModPackaging.md). An Editor test, a prebuilt Game fixture and a fresh production packaging run establish different coverage.

## Local checks

Use tool versions pinned by [Development CI](../.github/workflows/development.yml), the [.NET tool manifest](../.config/dotnet-tools.json) and [Ruff](../ruff.toml). From the repository root, select checks relevant to the change.

~~~sh
python Scripts/check_text.py
dotnet tool restore
python Scripts/check_format.py
ruff check --config ruff.toml .
python -m unittest discover -s Scripts -p 'test_*.py'
~~~

For public header and API changes, run the checks below and regenerate the reference. [Coding standards](CodingStandards.md#public-api-and-doxygen)

~~~sh
python Scripts/check_public_docs.py
python Scripts/check_doxygen_style.py
~~~

## Development CI and releases

[Development CI](../.github/workflows/development.yml) checks PR candidates with Code Quality, including copyright validation, and builds the native tools. Authorized engine jobs build and test Editor on Windows and Linux x64, and Game on Windows and Linux x64 and ARM64. The matching Editor publishes verified prerequisites before the Game job can finish. macOS jobs are paused. Development Result evaluates the exact candidate's jobs and case results. The checked-in [main ruleset](../.github/rulesets/protect-main.json) requires Code Quality and Development Result.

Maintainers configure the `development-engine` environment for authorized PR merge refs and deployments and use `UMFCI_READ_TOKEN` with read access limited to the private engine SDK distribution. For a fork, review the exact merge candidate, workflow and build scripts. From a trusted checkout with an authenticated GitHub CLI and Maintain or Admin permission, request validation for that SHA. Review again when the candidate changes.

~~~text
python Scripts/CI/approve_development.py <PR-number> <reviewed-merge-SHA>
~~~

Record the tested platform, engine, configuration and results for a release. Use the [publisher workflow](ModPackaging.md) and the [game release gates](Architecture.md#future-design-and-release-gates) for staged game and author kit validation.

## API documentation

Put the pinned Doxygen release on `PATH` and run `python Scripts/run_doxygen.py` from the repository root. Open `.tools/api-docs/html/index.html`. The default build treats documentation warnings as errors. The [API Pages workflow](../.github/workflows/pages.yml) uses the publishing mode and deploys from `main` pushes or manual runs when `API_PAGES_ENABLED=true`.

The organization site `Nelaric/nelaric.github.io` owns `docs.nelaric.com`. The project uses GitHub Actions as its Pages source and inherits the domain with its repository path. Leave the project's custom domain unset. For initial organization setup, use the [organization Pages template](../Setup/OrganizationPages/) with `docs` pointing to `nelaric.github.io` and enable HTTPS after domain validation. [Published API address](API/README.md)
