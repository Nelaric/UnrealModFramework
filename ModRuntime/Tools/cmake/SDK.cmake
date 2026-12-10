# Copyright (c) 2026 Nelaric Contributors

add_library(ModSDKToolCore STATIC
    Source/SDK/Packaging/BuildProgress.cpp
    Source/SDK/Packaging/BuildProgress.h
    Source/SDK/Packaging/SDKBuild.cpp
    Source/SDK/Packaging/ReleaseSDK.cpp
    Source/SDK/Packaging/ReleaseSDK.h
    Source/SDK/Packaging/SDKBuild.h
    Source/SDK/Packaging/SDKRequest.cpp
    Source/SDK/Packaging/SDKRequest.h
    Source/SDK/Packaging/SDKProject.cpp
    Source/SDK/Packaging/SDKProject.h
    Source/SDK/Packaging/StageFiles.cpp
    Source/SDK/Packaging/StageFiles.h
    Source/SDK/Packaging/Workspace.cpp
    Source/SDK/Packaging/Workspace.h
    Source/SDK/Bundle/BundleAssembly.cpp
    Source/SDK/Bundle/BundleAssembly.h
    Source/SDK/Bundle/BundleInventory.cpp
    Source/SDK/Bundle/BundleInventory.h
    Source/SDK/Bundle/BundlePublisher.cpp
    Source/SDK/Bundle/BundlePublisher.h
    Source/SDK/Bundle/BundleReuse.cpp
    Source/SDK/Bundle/BundleReuse.h
    Source/SDK/Bundle/SDKBundle.cpp
    Source/SDK/Bundle/SDKBundle.h
    Source/App/SDK/CommandDiagnostics.cpp
    Source/App/SDK/CommandDiagnostics.h
    Source/App/SDK/CommandLine.cpp
    Source/App/SDK/CommandLine.h
    Source/App/SDK/CommandOptions.cpp
    Source/App/SDK/CommandOptions.h
    Source/App/SDK/EditorBuildCommand.cpp
    Source/App/SDK/EditorBuildCommand.h
    Source/App/SDK/EditorBuildOptions.cpp
    Source/App/SDK/EditorBuildOptions.h
    Source/App/SDK/ResultOutput.cpp
    Source/App/SDK/ResultOutput.h
    Source/App/SDK/SDKBuildCommands.cpp
    Source/App/SDK/SDKBuildCommands.h
    Source/App/SDK/SDKInspectCommand.cpp
    Source/App/SDK/SDKInspectCommand.h
    Source/SDK/Editor/AuthorToolchains.cpp
    Source/SDK/Editor/AuthorToolchains.h
    Source/SDK/Editor/DevelopmentEditorResources.h
    Source/SDK/Editor/EditorBuild.cpp
    Source/SDK/Editor/EditorBuild.h
    Source/SDK/Editor/EditorPackage.cpp
    Source/SDK/Editor/EditorPackage.h
    Source/SDK/Editor/EditorPlugin.cpp
    Source/SDK/Editor/EditorPlugin.h
    Source/SDK/Editor/PluginSources.cpp
    Source/SDK/Editor/PluginSources.h
    Source/SDK/Generation/CppLiteral.cpp
    Source/SDK/Generation/CppLiteral.h
    Source/SDK/Generation/GeneratedFile.cpp
    Source/SDK/Generation/GeneratedFile.h
    Source/SDK/Generation/NativeSDKWriter.cpp
    Source/SDK/Generation/NativeSDKWriter.h
    Source/SDK/Generation/ReferenceWriter.cpp
    Source/SDK/Generation/ReferenceWriter.h
    Source/SDK/Generation/BehaviorStages.h
    Source/SDK/Generation/BlueprintBehaviorWriter.cpp
    Source/SDK/Generation/BlueprintBehaviorWriter.h
    Source/SDK/Generation/SDKPluginGenerator.cpp
    Source/SDK/Generation/SDKPluginGenerator.h
    Source/SDK/Generation/TypedMethodWriter.cpp
    Source/SDK/Generation/TypedMethodWriter.h
    Source/SDK/Manifest/ContractFields.cpp
    Source/SDK/Manifest/ContractFields.h
    Source/SDK/Manifest/ContractSchema.cpp
    Source/SDK/Manifest/ContractSchema.h
    Source/SDK/Manifest/ContractValidator.cpp
    Source/SDK/Manifest/ContractValidator.h
    Source/SDK/Manifest/JsonDocument.cpp
    Source/SDK/Manifest/JsonDocument.h
    Source/SDK/Manifest/PortableNames.cpp
    Source/SDK/Manifest/PortableNames.h
    Source/SDK/Manifest/SDKInputs.cpp
    Source/SDK/Manifest/SDKInputs.h
    Source/SDK/Manifest/TargetArtifacts.cpp
    Source/SDK/Manifest/TargetArtifacts.h
    Source/SDK/Manifest/SDKPlan.cpp
    Source/SDK/Manifest/SDKPlan.h
    Source/SDK/Process/ToolProcess.cpp
    Source/SDK/Process/ToolProcess.h
)

set(development_editor_resources "${CMAKE_CURRENT_SOURCE_DIR}/ModSDKTool/Resources/DevelopmentEditor")
set(development_editor_file_list "${development_editor_resources}/Files.cmake")
set(embed_development_editor "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedDevelopmentEditor.cmake")
include("${development_editor_file_list}")
set(development_editor_inputs "")
foreach(resource IN LISTS development_editor_files)
    development_editor_source_path("${resource}" source_path)
    list(APPEND development_editor_inputs "${source_path}")
endforeach()

set(development_editor_cpp "${CMAKE_CURRENT_BINARY_DIR}/SDK/generated/$<CONFIG>/DevelopmentEditorResources.cpp")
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

target_include_directories(ModSDKToolCore SYSTEM PRIVATE ThirdParty/nlohmann/include)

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
