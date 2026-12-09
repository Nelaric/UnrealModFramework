# Copyright (c) 2026 Nelaric Contributors

add_library(ModSourceToolCore STATIC
    Rewrite/HookSourceWriter.cpp
    Rewrite/HookSourceWriter.h
    Rewrite/SourceRequest.cpp
    Rewrite/SourceRequest.h
    Clang/Clang.cpp
    Clang/Clang.h
    Clang/CompilationDatabase.cpp
    Clang/CompilationDatabase.h
    Clang/CompileCommand.cpp
    Clang/CompileCommand.h
    Clang/TranslationUnitParser.cpp
    Clang/TranslationUnitParser.h
    ../../App/Source/CommandLine.cpp
    ../../App/Source/CommandLine.h
    ../../App/Source/HostLinkHeader.cpp
    ../../App/Source/HostLinkHeader.h
)

target_include_directories(ModSourceToolCore SYSTEM PRIVATE
    ../../ThirdParty/clang/include
    ../../ThirdParty/nlohmann/include
)
target_link_libraries(ModSourceToolCore PRIVATE ModToolSupport ModToolContracts ModToolExecution ${CMAKE_DL_LIBS})
if(WIN32)
    target_compile_definitions(ModSourceToolCore PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

target_compile_features(ModSourceToolCore PRIVATE cxx_std_20)
set_target_properties(ModSourceToolCore PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
)

if(MSVC)
    target_compile_options(ModSourceToolCore PRIVATE /W4 /permissive- /utf-8)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ModSourceToolCore PRIVATE -Wall -Wextra -Wpedantic)
endif()
