# Copyright (c) 2026 Nelaric Contributors

# The list names installed SDK paths. The function resolves their source files.
set(development_editor_files
    README.md
    README.zh-CN.md
    Resources/Icon128.png
    Source/DevelopmentEditor/DevelopmentEditor.Build.cs
    Source/DevelopmentEditor/Private/DevelopmentEditorModule.cpp
    Source/DevelopmentEditor/Private/ModServiceNode.h
    Source/DevelopmentEditor/Private/ModServiceNode.cpp
    Source/DevelopmentEditor/Private/ModServiceDetails.cpp
    Source/DevelopmentEditor/Private/Packaging/ModReflectedService.h
    Source/DevelopmentEditor/Private/ModPackageCommandlet.cpp
    Source/DevelopmentEditor/Private/ModPackageCommandlet.h
    Source/DevelopmentEditor/Private/ModPackageEditor.cpp
    Source/DevelopmentEditor/Private/ModPackageEditor.h
    Source/DevelopmentEditor/Private/ModToolbarMenu.h
    NativeSDK/UObject.h
    NativeSDK/ModReflection.h
    NativeSDK/ModArchive.h
    NativeSDK/ModInstance.h
    NativeSDK/ModNativeSDK.h
    NativeSDK/ModService.h
    Source/DevelopmentEditor/Private/Packaging/ModPackageBuilder.cpp
    Source/DevelopmentEditor/Private/Packaging/ModPackageBuilder.h
    Source/DevelopmentEditor/Private/Packaging/ModPackageImplementations.cpp
    Source/DevelopmentEditor/Private/Packaging/ModPackageImplementations.h
    Source/DevelopmentEditor/Private/Packaging/ModSdkPackageData.h
    Source/DevelopmentEditor/Private/Packaging/ModProjectPackage.cpp
    Source/DevelopmentEditor/Private/Packaging/ModProjectPackage.h
    Source/DevelopmentEditor/Private/Packaging/ModProjectCook.cpp
    Source/DevelopmentEditor/Private/Packaging/ModProjectCook.h
    Source/DevelopmentEditor/Private/Packaging/ModArchiveWriter.cpp
    Source/DevelopmentEditor/Private/Packaging/ModContract.h
    Source/DevelopmentEditor/Private/Packaging/ModServiceContract.h
    Source/DevelopmentEditor/Private/Packaging/ModServiceContract.cpp
    Source/DevelopmentEditor/Private/Packaging/ModAuthoring.h
    Source/DevelopmentEditor/Private/Packaging/ModAuthoring.cpp
    Source/DevelopmentEditor/Private/Packaging/ModAuthoringRegistry.inl
    Source/DevelopmentEditor/Private/Packaging/ModAuthorServices.h
    Source/DevelopmentEditor/Private/Packaging/ModAuthorServices.cpp
    Source/DevelopmentEditor/Private/Packaging/ModNativeServices.cpp
    Source/DevelopmentEditor/Private/Packaging/ModArchiveWriter.h
    Source/DevelopmentEditor/Private/Packaging/ModNativeCompile.cpp
    Source/DevelopmentEditor/Private/Packaging/ModNativeCompile.h
    Source/DevelopmentEditor/Private/Packaging/ModNativeSources.cpp
    Source/DevelopmentEditor/Private/Packaging/ModNativeSources.h
    Source/DevelopmentEditor/Private/Packaging/ModPackageTargets.inl
    Source/DevelopmentEditor/Private/Packaging/ModContentTargets.inl
    Source/DevelopmentEditor/Private/Packaging/ModPackageFormat.h
)

# The SDK compiles the same portable wire implementation as the host. Track
# additions under both source trees without bundling any other host modules.
if(NOT CMAKE_SCRIPT_MODE_FILE)
    set(track_editor_sources CONFIGURE_DEPENDS)
endif()
get_filename_component(format_dir "${CMAKE_CURRENT_LIST_DIR}/../../../../Source/Runtime/ModContentFormat" ABSOLUTE)
get_filename_component(compiler_dir
    "${CMAKE_CURRENT_LIST_DIR}/../../../Source/SDK/Templates/DevelopmentEditor/Private/Packaging/ModContentCompiler"
    ABSOLUTE)
file(GLOB_RECURSE format_sources ${track_editor_sources} RELATIVE "${format_dir}"
    "${format_dir}/Public/*.h" "${format_dir}/Public/*.inl"
    "${format_dir}/Private/*.h" "${format_dir}/Private/*.inl" "${format_dir}/Private/*.cpp")
file(GLOB_RECURSE compiler_sources ${track_editor_sources} RELATIVE "${compiler_dir}"
    "${compiler_dir}/*.h" "${compiler_dir}/*.inl" "${compiler_dir}/*.cpp")
list(TRANSFORM format_sources PREPEND "Source/ModContentFormat/")
list(TRANSFORM compiler_sources PREPEND "Source/DevelopmentEditor/Private/Packaging/ModContentCompiler/")
list(APPEND development_editor_files
    Source/ModContentFormat/ModContentFormat.Build.cs
    ${format_sources} ${compiler_sources})

function(development_editor_source_path resource output)
    if(resource MATCHES "^Source/ModContentFormat/(.+)$")
        set(resource "../../../../Source/Runtime/ModContentFormat/${CMAKE_MATCH_1}")
    elseif(resource STREQUAL "Resources/Icon128.png")
        set(resource "../../../../Resources/Icon128.png")
    elseif(resource STREQUAL "Source/DevelopmentEditor/Private/ModToolbarMenu.h")
        set(resource "../../../../Source/Editor/ModFrameworkEditor/Private/ModToolbarMenu.h")
    elseif(resource MATCHES "/ModPackageTargets[.]inl$")
        set(resource "../../../../Source/Runtime/ModHost/ModLoader/Public/ModPackageTargets.inl")
    elseif(resource MATCHES "/ModContentTargets[.]inl$")
        set(resource "../../../../Source/Runtime/ModHost/ModLoader/Public/ModContentTargets.inl")
    elseif(resource MATCHES "/ModReflectedService[.]h$")
        set(resource "../../../../Source/Runtime/ModHost/ModEnv/Public/ModReflectedService.h")
    elseif(resource MATCHES "/ModContract[.]h$")
        set(resource "../../../../Source/Runtime/ModHost/ModEnv/Public/ModContract.h")
    elseif(resource MATCHES "/(ModServiceContract[.](h|cpp))$")
        set(resource "../../../../Source/Runtime/ModHost/ModEnv/Private/${CMAKE_MATCH_1}")
    elseif(resource MATCHES "/ModPackageFormat[.]h$")
        set(resource "../../../../Source/Runtime/ModHost/ModLoader/Public/ModPackageFormat.h")
    elseif(resource STREQUAL "Source/DevelopmentEditor/DevelopmentEditor.Build.cs")
        set(resource "DevelopmentEditor.Build.cs")
    elseif(resource MATCHES "^Source/DevelopmentEditor/(Private/.+)$")
        set(resource "../../../Source/SDK/Templates/DevelopmentEditor/${CMAKE_MATCH_1}")
    elseif(resource MATCHES "^NativeSDK/")
        set(resource "../../../Source/SDK/Templates/${resource}")
    endif()
    set("${output}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/${resource}" PARENT_SCOPE)
endfunction()
