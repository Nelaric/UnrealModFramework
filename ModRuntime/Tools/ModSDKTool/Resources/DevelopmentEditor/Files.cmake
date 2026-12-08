# Copyright (c) 2026 Nelaric Contributors

# Paths are relative to the plugin root written by MDT.
set(development_editor_files
    README.md
    README.zh-CN.md
    Source/DevelopmentEditor/DevelopmentEditor.Build.cs
    Source/DevelopmentEditor/Private/DevelopmentEditorModule.cpp
    Source/DevelopmentEditor/Private/ModPackageCommandlet.cpp
    Source/DevelopmentEditor/Private/ModPackageCommandlet.h
    Source/DevelopmentEditor/Private/ModPackageEditor.cpp
    Source/DevelopmentEditor/Private/ModPackageEditor.h
    Source/DevelopmentEditor/Private/ModSDKBuildEditor.cpp
    Source/DevelopmentEditor/Private/ModSDKBuildEditor.h
    Resources/ModPackageTargets.inl
    Resources/Package.py
    Resources/Service.py
    Resources/Submit.py
    Resources/Toolchain.py
    Resources/NativeReflection.py
    Resources/AuthorSources.py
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
    Source/DevelopmentEditor/Private/Packaging/BinaryInspector.cpp
    Source/DevelopmentEditor/Private/Packaging/BinaryInspector.h
    Source/DevelopmentEditor/Private/Packaging/ImageReader.cpp
    Source/DevelopmentEditor/Private/Packaging/ImageReader.h
)

function(development_editor_source_path resource output)
    if(resource MATCHES "^Resources/(.+[.]py)$")
        set(resource "../../../../Packaging/${CMAKE_MATCH_1}")
    elseif(resource MATCHES "/ModPackageTargets[.]inl$" OR resource STREQUAL "Resources/ModPackageTargets.inl")
        set(resource "../../../../Source/Runtime/ModLoader/Private/ModPackageTargets.inl")
    elseif(resource MATCHES "/((BinaryInspector|ImageReader)[.](cpp|h))$")
        set(resource "../../../ModBuildTool/src/Binary/${CMAKE_MATCH_1}")
    elseif(resource MATCHES "^NativeSDK/")
        set(resource "../${resource}")
    endif()
    set("${output}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/${resource}" PARENT_SCOPE)
endfunction()
