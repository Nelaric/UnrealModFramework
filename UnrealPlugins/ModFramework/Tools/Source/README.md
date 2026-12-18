<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# ModTool source

`App/Application.cpp` handles command dispatch, help text, and argument parsing for `ModTool <group> <command>`. Each group parses everything after its selector and returns an exit code; structured output goes to stdout (or the requested output file), while progress logs go to stderr.

| Directory | Responsibility |
| --- | --- |
| `App/` | Command selection, argument validation, and result reporting. |
| `Analysis/Declarations/` | Scans export markers, resolves active UBT declarations, and emits contracts, host glue, and client ABI. |
| `Analysis/Hooks/` | Analyzes translation units and generates Hook source rewrites. |
| `HostBuild/` | Records and validates Editor metadata, drives UBT, and verifies linked host binaries. |
| `SDK/` | Validates contracts and target artifacts, builds the SDK, and publishes verified bundles. |
| `Workflows/` | Coordinates multi-step SDK builds triggered from the CLI or a live Editor. |
| `Execution/` | Task dependency graph, result ownership, failure propagation, and concurrency limits. |
| `Common/` and `Contracts/` | Shared file/hash utilities and the Hook source exchange format. |

## Execution and artifacts

Each analysis task owns a single libclang index and translation unit at a time. Declaration binding updates the shared model in input order, and Hook analyses merge at each module boundary. Taskflow runs the graph in `Execution/WorkflowPlan.cpp`: callers declare producer dependencies before reading outputs, failed tasks skip their dependents, and unrelated tasks finish before the first failure is surfaced.

SDK builds work from validated metadata and generated artifacts. Publication writes the manifest only after all files and final checks succeed, and refreshing an existing SDK maintains a recovery journal in case the build is interrupted.

## Target generation

`header generate` opens a UHT request in `Analysis/Declarations/Generation/TargetGeneration.cpp`. Declaration analysis builds the resolved `APIExport` model, which the renderer turns into host bridges, author SDK projections, and the client ABI. The artifact manifest stores input fingerprints and lists generated translation units.

## Artifact formats

The generated artifact manifest, SDK contract, and client ABI each carry independent format tags (currently schema 0), defined in [ArtifactProtocol.h](Contracts/ArtifactProtocol.h). SDK builds verify them against the selected target; regenerate build inputs and SDKs together after updating `ModTool`.

## Build inputs

The root `CMakeLists.txt` sits one directory up, with target recipes and resource embedding scripts in `../cmake/`. Build scripts emit release binaries under `../build/`. `Platform/` holds host OS, binary format, and compiler adapters for the native tool.

`SDK/Templates/` contains the C++ sources and headers embedded in the author SDK, while the resource manifest maps installed paths to templates, both author guides, and shared format headers. UHT compiles its own platform adapter directly from the runtime HAL module. [Build entry](../CMakeLists.txt) · [Resource manifest](../ModSDKTool/Resources/DevelopmentEditor/Files.cmake)

Guest C++ builds produce `Code/Main.wasm`, so keep generated WASM declarations in sync with [ModWasmProtocol.h](../../Source/Runtime/ModHost/ModWASM/Public/ModWasmProtocol.h). The UE client ABI, UMFMOD archive, WASM wire protocol, and extension manifest are all versioned independently. Note that native image inspection commands do not provide a guest loading path.

Inside a standalone author plugin, refer to the README next to the plugin descriptor. In a framework checkout, see [Files and command-line tools](../../../../Docs/Reference/Tools.md) and the [Mod author guide](../ModSDKTool/Resources/DevelopmentEditor/README.md).
