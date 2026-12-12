# Copyright (c) 2026 Nelaric Contributors

# The list names installed SDK paths. The function resolves their source files.
set(development_editor_files
    README.md
    README.zh-CN.md
    Source/DevelopmentEditor/DevelopmentEditor.Build.cs
    Source/DevelopmentEditor/Private/DevelopmentEditorModule.cpp
    Source/DevelopmentEditor/Private/ModPackageCommandlet.cpp
    Source/DevelopmentEditor/Private/ModPackageCommandlet.h
    Source/DevelopmentEditor/Private/ModPackageEditor.cpp
    Source/DevelopmentEditor/Private/ModPackageEditor.h
    NativeSDK/UObject.h
    NativeSDK/ModReflection.h
    NativeSDK/ModArchive.h
    NativeSDK/ModInstance.h
    NativeSDK/ModNativeSDK.h
    Source/DevelopmentEditor/Private/Packaging/ModPackageBuilder.cpp
    Source/DevelopmentEditor/Private/Packaging/ModPackageBuilder.h
    Source/DevelopmentEditor/Private/Packaging/ModSdkPackageData.h
    Source/DevelopmentEditor/Private/Packaging/ModProjectPackage.cpp
    Source/DevelopmentEditor/Private/Packaging/ModProjectPackage.h
    Source/DevelopmentEditor/Private/Packaging/ModProjectCook.cpp
    Source/DevelopmentEditor/Private/Packaging/ModProjectCook.h
    Source/DevelopmentEditor/Private/Packaging/ModArchiveWriter.cpp
    Source/DevelopmentEditor/Private/Packaging/ModArchiveWriter.h
    Source/DevelopmentEditor/Private/Packaging/ModNativeCompile.cpp
    Source/DevelopmentEditor/Private/Packaging/ModNativeCompile.h
    Source/DevelopmentEditor/Private/Packaging/ModNativeSources.cpp
    Source/DevelopmentEditor/Private/Packaging/ModNativeSources.h
    Source/DevelopmentEditor/Private/Packaging/ModPackageTargets.inl
    Source/DevelopmentEditor/Private/Packaging/ModContentTargets.inl
    Source/DevelopmentEditor/Private/Packaging/ModAuthorNativeImage.cpp
    Source/DevelopmentEditor/Private/Packaging/ModAuthorNativeImage.h
)

function(development_editor_source_path resource output)
    if(resource MATCHES "/ModPackageTargets[.]inl$")
        set(resource "../../../../Source/Runtime/ModLoader/Private/ModPackageTargets.inl")
    elseif(resource MATCHES "/ModContentTargets[.]inl$")
        set(resource "../../../../Source/Runtime/ModLoader/Private/ModContentTargets.inl")
    elseif(resource MATCHES "/ModAuthorNativeImage[.](cpp|h)$")
        # The author Editor compiles the UE-owned validator in its private module.
        if(CMAKE_MATCH_1 STREQUAL "cpp")
            set(resource "../../../../Source/Runtime/Core/HAL/Private/AuthorSDK/ModAuthorNativeImage.inl")
        else()
            set(resource "../../../../Source/Runtime/Core/HAL/Private/AuthorSDK/ModAuthorNativeImage.h")
        endif()
    elseif(resource STREQUAL "Source/DevelopmentEditor/DevelopmentEditor.Build.cs")
        set(resource "DevelopmentEditor.Build.cs")
    elseif(resource MATCHES "^Source/DevelopmentEditor/(Private/.+)$")
        set(resource "../../../Source/SDK/Templates/DevelopmentEditor/${CMAKE_MATCH_1}")
    elseif(resource MATCHES "^NativeSDK/")
        set(resource "../../../Source/SDK/Templates/${resource}")
    endif()
    set("${output}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/${resource}" PARENT_SCOPE)
endfunction()
