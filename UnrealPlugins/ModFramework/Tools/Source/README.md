<!-- Copyright (c) 2026 Nelaric Contributors -->

# ModTool source

`App/Application.cpp` contains the dispatch, help, and argument parsing for
`ModTool <group> <command>`. Each group receives the arguments after its selector and
returns an exit status. Commands that produce structured results write them
to stdout or the requested result file. Progress goes to stderr.

| Directory | Responsibility |
| --- | --- |
| `App/` | Command selection, argument validation and result reporting. |
| `Analysis/Declarations/` | Scans export markers and resolves the active UBT declarations. Publishes the contract, host glue and native ABI. |
| `Analysis/Hooks/` | Analyzes translation units and builds Hook source replacements. |
| `HostBuild/` | Records and validates Editor metadata, drives UBT and verifies linked host images. |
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

## Target generation

The `generate` command opens a UHT request in
`Analysis/Declarations/Generation/TargetGeneration.cpp`. Declaration analysis
builds the resolved `APIExport` model, then the artifact renderer uses that
model for the host bridge, author SDK projection and native ABI. The artifact
manifest records input fingerprints and identifies generated compilation units.

## Artifact formats

ModTool reads and writes v0 of UEMod's versioned artifacts. The central tags for generated artifacts, the SDK contract and the client ABI are in [ArtifactProtocol.h](Contracts/ArtifactProtocol.h). The SDK build validates their contents against the selected target. Regenerate the build inputs and SDK together after updating the tool.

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
