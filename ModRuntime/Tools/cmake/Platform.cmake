# Copyright (c) 2026 Nelaric Contributors

add_library(ModToolPlatform STATIC
    Source/Platform/Host/Resources.cpp
    Source/Platform/Host/SharedLibrary.cpp
    Source/Platform/Host/Files/BuildLock.cpp
    Source/Platform/Host/Files/DirectoryReplacement.cpp
    Source/Platform/Host/Files/Executable.cpp
    Source/Platform/Host/Files/File.cpp
    Source/Platform/Host/Files/Path.cpp
    Source/Platform/Host/Files/TemporaryName.cpp
    Source/Platform/Host/Process/EnvironmentBlock.cpp
    Source/Platform/Host/Process/EnvironmentKeyLess.cpp
    Source/Platform/Host/Process/Handle.cpp
    Source/Platform/Host/Process/Process.cpp
    Source/Platform/Host/Process/ProcessArguments.cpp
    Source/Platform/Host/Process/ProcessEnvironment.cpp
    Source/Platform/Host/Process/ProcessOutput.cpp
    Source/Platform/Target/Binary/BinaryInspector.cpp
    Source/Platform/Target/Binary/ImageReader.cpp
    Source/Platform/Toolchain/CompilerDialect.cpp
    Source/Platform/Toolchain/ResponseFile.cpp
    Source/Platform/Unreal/EditorProcess.cpp
    Source/Platform/Unreal/UnrealDotnet.cpp)
target_include_directories(ModToolPlatform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Source/Platform")
target_include_directories(ModToolPlatform SYSTEM PRIVATE ThirdParty/nlohmann/include)
target_compile_features(ModToolPlatform PUBLIC cxx_std_20)
target_link_libraries(ModToolPlatform PRIVATE ${CMAKE_DL_LIBS})
set_target_properties(ModToolPlatform PROPERTIES CXX_EXTENSIONS NO)
if(WIN32)
    target_sources(ModToolPlatform PRIVATE Source/Platform/Host/Windows/ProcessRunner.cpp)
    target_compile_definitions(ModToolPlatform PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(ModToolPlatform PRIVATE KtmW32)
else()
    target_sources(ModToolPlatform PRIVATE Source/Platform/Host/Posix/ProcessRunner.cpp)
endif()
if(MSVC)
    target_compile_options(ModToolPlatform PRIVATE /W4 /permissive- /utf-8)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ModToolPlatform PRIVATE -Wall -Wextra -Wpedantic)
endif()

function(modtool_add_platform_entry target)
    if(WIN32)
        target_sources(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../Source/Platform/Host/Windows/Entry.cpp")
    else()
        target_sources(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../Source/Platform/Host/Posix/Entry.cpp")
    endif()
endfunction()

add_library(ModToolAuthorToolchains STATIC Source/Platform/Toolchain/AuthorToolchains.cpp)
target_link_libraries(ModToolAuthorToolchains PRIVATE ModToolPlatform ModToolSupport)
target_include_directories(ModToolAuthorToolchains SYSTEM PRIVATE ThirdParty/nlohmann/include)
target_compile_features(ModToolAuthorToolchains PUBLIC cxx_std_20)
set_target_properties(ModToolAuthorToolchains PROPERTIES CXX_EXTENSIONS NO)
if(WIN32)
    target_compile_definitions(ModToolAuthorToolchains PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
