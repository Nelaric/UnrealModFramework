# Copyright (c) 2026 Nelaric Contributors

add_library(ModToolPlatform STATIC
    Host/Resources.cpp
    Host/SharedLibrary.cpp
    Host/Files/BuildLock.cpp
    Host/Files/DirectoryReplacement.cpp
    Host/Files/Executable.cpp
    Host/Files/File.cpp
    Host/Files/Path.cpp
    Host/Files/TemporaryName.cpp
    Host/Process/EnvironmentBlock.cpp
    Host/Process/EnvironmentKeyLess.cpp
    Host/Process/Handle.cpp
    Host/Process/Process.cpp
    Host/Process/ProcessArguments.cpp
    Host/Process/ProcessEnvironment.cpp
    Host/Process/ProcessOutput.cpp
    Target/Binary/BinaryInspector.cpp
    Target/Binary/ImageReader.cpp
    Toolchain/CompilerDialect.cpp
    Toolchain/ResponseFile.cpp
    Unreal/EditorProcess.cpp
    Unreal/UnrealDotnet.cpp)
target_include_directories(ModToolPlatform PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(ModToolPlatform SYSTEM PRIVATE ../Tools/ThirdParty/nlohmann/include)
target_compile_features(ModToolPlatform PUBLIC cxx_std_20)
target_link_libraries(ModToolPlatform PRIVATE ${CMAKE_DL_LIBS})
set_target_properties(ModToolPlatform PROPERTIES CXX_EXTENSIONS NO)
if(WIN32)
    target_sources(ModToolPlatform PRIVATE Host/Windows/ProcessRunner.cpp)
    target_compile_definitions(ModToolPlatform PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(ModToolPlatform PRIVATE KtmW32)
else()
    target_sources(ModToolPlatform PRIVATE Host/Posix/ProcessRunner.cpp)
endif()
if(MSVC)
    target_compile_options(ModToolPlatform PRIVATE /W4 /permissive- /utf-8)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ModToolPlatform PRIVATE -Wall -Wextra -Wpedantic)
endif()

function(modtool_add_platform_entry target)
    if(WIN32)
        target_sources(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Host/Windows/Entry.cpp")
    else()
        target_sources(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Host/Posix/Entry.cpp")
    endif()
endfunction()

add_library(ModToolAuthorToolchains STATIC Toolchain/AuthorToolchains.cpp)
target_link_libraries(ModToolAuthorToolchains PRIVATE ModToolPlatform ModToolSupport)
target_include_directories(ModToolAuthorToolchains SYSTEM PRIVATE ../Tools/ThirdParty/nlohmann/include)
target_compile_features(ModToolAuthorToolchains PUBLIC cxx_std_20)
set_target_properties(ModToolAuthorToolchains PROPERTIES CXX_EXTENSIONS NO)
if(WIN32)
    target_compile_definitions(ModToolAuthorToolchains PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
