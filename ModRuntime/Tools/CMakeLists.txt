# Copyright (c) 2026 Nelaric Contributors

cmake_minimum_required(VERSION 3.20)

project(UnrealModFrameworkTool LANGUAGES CXX)

if(DEFINED UMF_EXPECTED_COMPILER_ID AND NOT CMAKE_CXX_COMPILER_ID STREQUAL UMF_EXPECTED_COMPILER_ID)
    message(FATAL_ERROR
        "Expected compiler '${UMF_EXPECTED_COMPILER_ID}', but '${CMAKE_CXX_COMPILER_ID}' was detected "
        "at '${CMAKE_CXX_COMPILER}'. Check CXX and TOOLCHAIN_DIR."
    )
endif()

if(NOT DEFINED UMF_RELEASE_TOOL_OUTPUT_ROOT AND CMAKE_BINARY_DIR STREQUAL "${CMAKE_CURRENT_SOURCE_DIR}/build")
    set(UMF_RELEASE_TOOL_OUTPUT_ROOT "${CMAKE_BINARY_DIR}")
endif()

include(cmake/Common.cmake)
include(cmake/Platform.cmake)

add_library(ModToolExecution STATIC Source/Execution/WorkflowPlan.cpp)
target_include_directories(ModToolExecution SYSTEM PRIVATE ThirdParty/taskflow/include)
target_include_directories(ModToolExecution PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Source")
target_link_libraries(ModToolExecution PUBLIC ModToolPlatform)
target_compile_features(ModToolExecution PUBLIC cxx_std_20)
set_target_properties(ModToolExecution PROPERTIES CXX_EXTENSIONS NO)

add_library(ModToolContracts STATIC
    Source/Contracts/ArtifactProtocol.h
    Source/Contracts/HookProtocol.cpp)
target_include_directories(ModToolContracts SYSTEM PUBLIC ThirdParty/nlohmann/include)
target_link_libraries(ModToolContracts PUBLIC ModToolSupport)

set(modtool_groups ModBuildTool ModSourceTool ModHeaderTool ModSDKTool)
include(cmake/HostBuild.cmake)
include(cmake/HookAnalysis.cmake)
include(cmake/DeclarationAnalysis.cmake)
include(cmake/SDK.cmake)

add_executable(ModTool
    Source/App/Application.cpp
    Source/App/Application.h
    Source/App/Command.h
    Source/Workflows/DevelopmentSDK.cpp
    Source/Workflows/DevelopmentSDK.h
    Source/Workflows/EditorSDKTask.cpp
    Source/Workflows/EditorSDKTask.h)
modtool_add_platform_entry(ModTool)
target_link_libraries(ModTool PRIVATE ModBuildToolCore ModSourceToolCore ModHeaderToolCore ModSDKToolCore ModToolContracts)
target_compile_features(ModTool PRIVATE cxx_std_20)
set_target_properties(ModTool PROPERTIES CXX_EXTENSIONS NO
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>")
if(UMF_RELEASE_TOOL_OUTPUT_ROOT)
    set_target_properties(ModTool PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${UMF_RELEASE_TOOL_OUTPUT_ROOT}/ModTool")
endif()
if(MSVC)
    target_compile_options(ModTool PRIVATE /W4 /permissive- /utf-8)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ModTool PRIVATE -Wall -Wextra -Wpedantic)
endif()

set(license_root "${CMAKE_CURRENT_SOURCE_DIR}/..")
if(NOT EXISTS "${license_root}/LICENSE")
    set(license_root "${license_root}/..")
endif()
add_custom_command(TARGET ModTool POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:ModTool>/Licenses"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${license_root}/LICENSE"
        "$<TARGET_FILE_DIR:ModTool>/Licenses/UnrealModFramework.LICENSE"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/nlohmann/LICENSE.MIT"
        "$<TARGET_FILE_DIR:ModTool>/Licenses/nlohmann.LICENSE.MIT"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${license_root}/NOTICE.md"
        "$<TARGET_FILE_DIR:ModTool>/Licenses/"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/taskflow/LICENSE"
        "$<TARGET_FILE_DIR:ModTool>/Licenses/Taskflow.LICENSE"
    VERBATIM)

# The early UBT callbacks and scripts may still select a tool by its old filename.
# Each name is the same linked program and dispatches directly from argv[0].
foreach(tool IN LISTS modtool_groups)
    if(UMF_RELEASE_TOOL_OUTPUT_ROOT)
        set(compatibility_dir "$<IF:$<CONFIG:Release>,${UMF_RELEASE_TOOL_OUTPUT_ROOT}/${tool},$<TARGET_FILE_DIR:ModTool>>")
    else()
        set(compatibility_dir "$<TARGET_FILE_DIR:ModTool>")
    endif()
    add_custom_target(${tool} ALL
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${compatibility_dir}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:ModTool>"
            "${compatibility_dir}/${tool}${CMAKE_EXECUTABLE_SUFFIX}"
        DEPENDS ModTool
        VERBATIM)
    if(tool STREQUAL "ModSDKTool" AND UMF_RELEASE_TOOL_OUTPUT_ROOT)
        add_custom_command(TARGET ${tool} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_directory "$<TARGET_FILE_DIR:ModTool>/Licenses"
                "${UMF_RELEASE_TOOL_OUTPUT_ROOT}/${tool}/Licenses"
            VERBATIM)
    endif()
endforeach()

# NMake treats target names that differ only in case as the same target.
add_custom_target(ModRuntimeUhtTools)
add_dependencies(ModRuntimeUhtTools ModBuildTool ModHeaderTool ModSourceTool)
