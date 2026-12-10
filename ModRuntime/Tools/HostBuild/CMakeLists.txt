# Copyright (c) 2026 Nelaric Contributors

add_library(ModBuildToolCore STATIC
    Archive/ArchiveInspector.cpp
    Archive/ArchiveInspector.h
    Archive/ArchiveReader.cpp
    Archive/ArchiveReader.h
    ArchiveBuild/ArchiveWitness.cpp
    ArchiveBuild/ArchiveWitness.h
    ArchiveBuild/BuildInputs.cpp
    ArchiveBuild/BuildInputs.h
    ArchiveBuild/BuildRecipe.cpp
    ArchiveBuild/BuildRecipe.h
    ArchiveBuild/CompilerDependencies.cpp
    ArchiveBuild/CompilerDependencies.h
    ArchiveBuild/ContextDocument.cpp
    ArchiveBuild/ContextDocument.h
    ArchiveBuild/HostBuild.cpp
    ArchiveBuild/HostBuild.h
    ArchiveBuild/HostCompiler.cpp
    ArchiveBuild/HostCompiler.h
    ArchiveBuild/HostContext.cpp
    ArchiveBuild/HostContext.h
    ArchiveBuild/HostPlan.cpp
    ArchiveBuild/HostPlan.h
    ArchiveBuild/HostPublisher.cpp
    ArchiveBuild/HostPublisher.h
    ArchiveBuild/LinkReceiptVerifier.cpp
    ArchiveBuild/LinkReceiptVerifier.h
    ArchiveBuild/OwnedStage.cpp
    ArchiveBuild/OwnedStage.h
    ArchiveBuild/RecipeValidation.cpp
    ArchiveBuild/RecipeValidation.h
    ArchiveBuild/Request.cpp
    ArchiveBuild/Request.h
    Unreal/EditorBuildState.cpp
    Unreal/EditorBuildState.h
    Unreal/MetadataBundle.cpp
    Unreal/MetadataBundle.h
    Unreal/UEInvocation.cpp
    Unreal/UEInvocation.h
    Unreal/UEBuildAdapter.cpp
    Unreal/UEBuildAdapter.h
    Unreal/UEHookActions.cpp
    Unreal/UEHookActions.h
    Unreal/UEHookBuild.cpp
    Unreal/UEHookBuild.h
    Unreal/UEHostRules.cpp
    Unreal/UEHostRules.h
    Unreal/UEProjectBuild.cpp
    Unreal/UEProjectBuild.h
    Unreal/UETargetReceipt.cpp
    Unreal/UETargetReceipt.h
    ../App/HostBuild/CommandArguments.cpp
    ../App/HostBuild/CommandArguments.h
    ../App/HostBuild/CommandLine.cpp
    ../App/HostBuild/CommandLine.h
    ../App/HostBuild/HashCommand.cpp
    ../App/HostBuild/HashCommand.h
    ../App/HostBuild/HostCommands.cpp
    ../App/HostBuild/HostCommands.h
    ../App/HostBuild/InspectionCommands.cpp
    ../App/HostBuild/InspectionCommands.h
    ../App/HostBuild/UECommands.cpp
    ../App/HostBuild/UECommands.h
    ../App/HostBuild/Version.cpp
    ../App/HostBuild/Version.h
)

target_include_directories(ModBuildToolCore SYSTEM PRIVATE ../ThirdParty/nlohmann/include)

target_include_directories(ModBuildToolCore PRIVATE ../../Source/Runtime/ExportMetadata/Public)

target_link_libraries(ModBuildToolCore PRIVATE ModToolSupport ModToolExecution)

if(WIN32)
    target_compile_definitions(ModBuildToolCore PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

target_compile_features(ModBuildToolCore PRIVATE cxx_std_20)
set_target_properties(ModBuildToolCore PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
)

if(MSVC)
    target_compile_options(ModBuildToolCore PRIVATE /W4 /permissive- /utf-8)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ModBuildToolCore PRIVATE -Wall -Wextra -Wpedantic)
endif()
