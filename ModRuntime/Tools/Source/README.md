<!-- Copyright (c) 2026 Nelaric Contributors -->

# ModTool source

`App/Application` dispatches the unified CLI and the four compatibility
executables. Each group receives its executable name at argument index zero
and returns an exit status. Commands that produce structured results write
them to stdout or the requested result file. Progress goes to stderr.

| Directory | Responsibility |
| --- | --- |
| `App/` | Command selection, argument validation and result reporting. |
| `Analysis/Declarations/` | Scans export markers and resolves the active UBT declarations. Publishes the contract, host glue and native ABI. |
| `Analysis/Hooks/` | Analyzes translation units and builds Hook source replacements. |
| `HostBuild/` | Records and validates Editor metadata, drives UBT and verifies host archives and linked images. |
| `SDK/` | Validates the contract and target artifacts, builds the SDK and publishes verified bundles. |
| `Workflows/` | Coordinates multi-step SDK builds from the CLI or a running Editor. |
| `Execution/` | Models task dependencies, result ownership, failure propagation and concurrency limits. |
| `Common/` and `Contracts/` | Shared file and hash helpers and the Hook source exchange format. |

## Execution and artifacts

Analysis tasks own one libclang index and translation unit at a time.
Declaration binding updates the shared model in input order. Hook analyses
merge at each module boundary. Taskflow schedules operations in
`Execution/WorkflowPlan.cpp`. Callers declare producer dependencies before
reading a result. Failed tasks suppress their dependents, and independent work
finishes before the caller receives the first failure.

SDK builds consume validated metadata and generated artifacts. Publication
commits the manifest after its files and final checks. A refresh of the current
SDK keeps a recovery journal in case the build is interrupted.

## Artifact formats

The current format tags and schema versions are declared in
[ArtifactProtocol.h](Contracts/ArtifactProtocol.h). MHT writes the artifacts
and MDT validates their content against the selected target. SDK settings
are read and validated by the SDK build in the game project.

## Build inputs

The CMake entry point is one directory up. The target recipes and resource
embedding script live in `../cmake/`. Release executables are
published under `../build/` by the build scripts. `Platform/` owns the native
tool's host, binary format and compiler adapters.

`SDK/Templates/` owns the C++ source and headers embedded in the authoring
SDK. The resource manifest also stages the UE author image validator from
`../../Source/Runtime/Core/HAL/Private/AuthorSDK/`. UHT compiles its own
platform adapter from the same HAL module.
[Build entry](../CMakeLists.txt) · [Resource manifest](../ModSDKTool/Resources/DevelopmentEditor/Files.cmake)
