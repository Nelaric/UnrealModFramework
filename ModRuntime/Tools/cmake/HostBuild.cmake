# Copyright (c) 2026 Nelaric Contributors

add_library(ModBuildToolCore STATIC
    Source/HostBuild/Archive/ArchiveInspector.cpp
    Source/HostBuild/Archive/ArchiveInspector.h
    Source/HostBuild/Archive/ArchiveReader.cpp
    Source/HostBuild/Archive/ArchiveReader.h
    Source/HostBuild/ArchiveBuild/CompilerDependencies.cpp
    Source/HostBuild/ArchiveBuild/CompilerDependencies.h
    Source/HostBuild/ArchiveBuild/ContextDocument.cpp
    Source/HostBuild/ArchiveBuild/ContextDocument.h
    Source/HostBuild/ArchiveBuild/OwnedStage.cpp
    Source/HostBuild/ArchiveBuild/OwnedStage.h
    Source/HostBuild/Unreal/EditorBuildState.cpp
    Source/HostBuild/Unreal/EditorBuildState.h
    Source/HostBuild/Unreal/MetadataBundle.cpp
    Source/HostBuild/Unreal/MetadataBundle.h
    Source/HostBuild/Unreal/UEInvocation.cpp
    Source/HostBuild/Unreal/UEInvocation.h
    Source/HostBuild/Unreal/UEBuildAdapter.cpp
    Source/HostBuild/Unreal/UEBuildAdapter.h
    Source/HostBuild/Unreal/UEHookActions.cpp
    Source/HostBuild/Unreal/UEHookActions.h
    Source/HostBuild/Unreal/UEHookBuild.cpp
    Source/HostBuild/Unreal/UEHookBuild.h
    Source/HostBuild/Unreal/UEHostRules.cpp
    Source/HostBuild/Unreal/UEHostRules.h
    Source/HostBuild/Unreal/UEProjectBuild.cpp
    Source/HostBuild/Unreal/UEProjectBuild.h
    Source/HostBuild/Unreal/UETargetReceipt.cpp
    Source/HostBuild/Unreal/UETargetReceipt.h
    Source/App/HostBuild/CommandArguments.h
    Source/App/HostBuild/HashCommand.cpp
    Source/App/HostBuild/HashCommand.h
    Source/App/HostBuild/InspectionCommands.cpp
    Source/App/HostBuild/InspectionCommands.h
    Source/App/HostBuild/UECommands.cpp
    Source/App/HostBuild/UECommands.h
    Source/App/HostBuild/Version.h
)

target_include_directories(ModBuildToolCore SYSTEM PRIVATE ThirdParty/nlohmann/include)

target_include_directories(ModBuildToolCore PRIVATE ../Source/Runtime/ExportMetadata/Public)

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
