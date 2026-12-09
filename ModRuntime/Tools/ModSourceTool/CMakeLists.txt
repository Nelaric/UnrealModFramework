# Copyright (c) 2026 Nelaric Contributors

cmake_minimum_required(VERSION 3.20)

project(ModSourceTool LANGUAGES CXX)

if(NOT TARGET ModToolSupport)
    add_subdirectory(../Common ModToolSupport)
endif()

add_executable(ModSourceTool
    src/main.cpp
    src/Analysis/HookSourceWriter.cpp
    src/Analysis/HookSourceWriter.h
    src/Analysis/SourceRequest.cpp
    src/Analysis/SourceRequest.h
    src/Application.cpp
    src/Application.h
    src/Clang/Clang.cpp
    src/Clang/Clang.h
    src/Clang/CompilationDatabase.cpp
    src/Clang/CompilationDatabase.h
    src/Clang/CompileCommand.cpp
    src/Clang/CompileCommand.h
    src/Clang/TranslationUnitParser.cpp
    src/Clang/TranslationUnitParser.h
    src/Cli/CommandLine.cpp
    src/Cli/CommandLine.h
    src/Cli/HostLinkHeader.cpp
    src/Cli/HostLinkHeader.h
)

target_include_directories(ModSourceTool SYSTEM PRIVATE
    ../ThirdParty/clang/include
    ../ThirdParty/nlohmann/include
)
target_link_libraries(ModSourceTool PRIVATE ModToolSupport ${CMAKE_DL_LIBS})
if(WIN32)
    target_compile_definitions(ModSourceTool PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

target_compile_features(ModSourceTool PRIVATE cxx_std_20)
set_target_properties(ModSourceTool PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
)

if(MSVC)
    target_compile_options(ModSourceTool PRIVATE /W4 /permissive- /utf-8)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ModSourceTool PRIVATE -Wall -Wextra -Wpedantic)
endif()
