# Copyright (c) 2026 Nelaric Contributors

add_library(ModSDKToolCore STATIC
    Packaging/BuildProgress.cpp
    Packaging/BuildProgress.h
    Packaging/SDKBuild.cpp
    Packaging/ReleaseSDK.cpp
    Packaging/ReleaseSDK.h
    Packaging/SDKBuild.h
    Packaging/SDKRequest.cpp
    Packaging/SDKRequest.h
    Packaging/SDKProject.cpp
    Packaging/SDKProject.h
    Packaging/StageFiles.cpp
    Packaging/StageFiles.h
    Packaging/Workspace.cpp
    Packaging/Workspace.h
    Bundle/BundleAssembly.cpp
    Bundle/BundleAssembly.h
    Bundle/BundleInventory.cpp
    Bundle/BundleInventory.h
    Bundle/BundlePublisher.cpp
    Bundle/BundlePublisher.h
    Bundle/BundleReuse.cpp
    Bundle/BundleReuse.h
    Bundle/SDKBundle.cpp
    Bundle/SDKBundle.h
    ../App/SDK/CommandDiagnostics.cpp
    ../App/SDK/CommandDiagnostics.h
    ../App/SDK/CommandLine.cpp
    ../App/SDK/CommandLine.h
    ../App/SDK/CommandOptions.cpp
    ../App/SDK/CommandOptions.h
    ../App/SDK/EditorBuildCommand.cpp
    ../App/SDK/EditorBuildCommand.h
    ../App/SDK/EditorBuildOptions.cpp
    ../App/SDK/EditorBuildOptions.h
    ../App/SDK/ResultOutput.cpp
    ../App/SDK/ResultOutput.h
    ../App/SDK/SDKBuildCommands.cpp
    ../App/SDK/SDKBuildCommands.h
    ../App/SDK/SDKInspectCommand.cpp
    ../App/SDK/SDKInspectCommand.h
    Editor/AuthorToolchains.cpp
    Editor/AuthorToolchains.h
    Editor/DevelopmentEditorResources.h
    Editor/EditorBuild.cpp
    Editor/EditorBuild.h
    Editor/EditorPackage.cpp
    Editor/EditorPackage.h
    Editor/EditorPlugin.cpp
    Editor/EditorPlugin.h
    Editor/PluginSources.cpp
    Editor/PluginSources.h
    Generation/CppLiteral.cpp
    Generation/CppLiteral.h
    Generation/GeneratedFile.cpp
    Generation/GeneratedFile.h
    Generation/NativeSDKWriter.cpp
    Generation/NativeSDKWriter.h
    Generation/ReferenceWriter.cpp
    Generation/ReferenceWriter.h
    Generation/BehaviorStages.h
    Generation/BlueprintBehaviorWriter.cpp
    Generation/BlueprintBehaviorWriter.h
    Generation/SDKPluginGenerator.cpp
    Generation/SDKPluginGenerator.h
    Generation/TypedMethodWriter.cpp
    Generation/TypedMethodWriter.h
    Manifest/ContractFields.cpp
    Manifest/ContractFields.h
    Manifest/ContractSchema.cpp
    Manifest/ContractSchema.h
    Manifest/ContractValidator.cpp
    Manifest/ContractValidator.h
    Manifest/JsonDocument.cpp
    Manifest/JsonDocument.h
    Manifest/PortableNames.cpp
    Manifest/PortableNames.h
    Manifest/SDKInputs.cpp
    Manifest/SDKInputs.h
    Manifest/TargetArtifacts.cpp
    Manifest/TargetArtifacts.h
    Manifest/SDKPlan.cpp
    Manifest/SDKPlan.h
    Process/ToolProcess.cpp
    Process/ToolProcess.h
)

set(development_editor_resources "${CMAKE_CURRENT_SOURCE_DIR}/../ModSDKTool/Resources/DevelopmentEditor")
set(development_editor_file_list "${development_editor_resources}/Files.cmake")
set(embed_development_editor "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedDevelopmentEditor.cmake")
include("${development_editor_file_list}")
set(development_editor_inputs "")
foreach(resource IN LISTS development_editor_files)
    development_editor_source_path("${resource}" source_path)
    list(APPEND development_editor_inputs "${source_path}")
endforeach()

set(development_editor_cpp "${CMAKE_CURRENT_BINARY_DIR}/generated/$<CONFIG>/DevelopmentEditorResources.cpp")
add_custom_command(
    OUTPUT "${development_editor_cpp}"
    COMMAND "${CMAKE_COMMAND}"
        "-DRESOURCE_DIRECTORY=${development_editor_resources}"
        "-DOUTPUT_FILE=${development_editor_cpp}"
        -P "${embed_development_editor}"
    DEPENDS "${embed_development_editor}" "${development_editor_file_list}" ${development_editor_inputs}
    VERBATIM
)
target_sources(ModSDKToolCore PRIVATE "${development_editor_cpp}")

target_include_directories(ModSDKToolCore SYSTEM PRIVATE ../ThirdParty/nlohmann/include)

target_link_libraries(ModSDKToolCore PRIVATE ModToolSupport ModToolExecution ModToolAuthorToolchains)

if(WIN32)
    target_compile_definitions(ModSDKToolCore PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

target_compile_features(ModSDKToolCore PRIVATE cxx_std_20)
set_target_properties(ModSDKToolCore PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
)
