# Copyright (c) 2026 Nelaric Contributors

add_library(ModSourceToolCore STATIC
    Source/Analysis/Hooks/Rewrite/HookSourceWriter.cpp
    Source/Analysis/Hooks/Rewrite/HookSourceWriter.h
    Source/Analysis/Hooks/Rewrite/SourceRequest.cpp
    Source/Analysis/Hooks/Rewrite/SourceRequest.h
    Source/Analysis/Hooks/Clang/Clang.cpp
    Source/Analysis/Hooks/Clang/Clang.h
    Source/Analysis/Hooks/Clang/CompilationDatabase.cpp
    Source/Analysis/Hooks/Clang/CompilationDatabase.h
    Source/Analysis/Hooks/Clang/CompileCommand.cpp
    Source/Analysis/Hooks/Clang/CompileCommand.h
    Source/Analysis/Hooks/Clang/TranslationUnitParser.cpp
    Source/Analysis/Hooks/Clang/TranslationUnitParser.h
    Source/App/Source/CommandLine.cpp
    Source/App/Source/CommandLine.h
    Source/App/Source/HostLinkHeader.cpp
    Source/App/Source/HostLinkHeader.h
)

target_include_directories(ModSourceToolCore SYSTEM PRIVATE
    ThirdParty/clang/include
    ThirdParty/nlohmann/include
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
