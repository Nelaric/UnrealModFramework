# Copyright (c) 2026 Nelaric Contributors

add_library(ModToolSupport STATIC
    Files/PathName.cpp
    Files/PathName.h
    Files/ProjectDescriptor.cpp
    Files/ProjectDescriptor.h
    Files/WatchedFiles.cpp
    Files/WatchedFiles.h
    Hash/Hash.cpp
    Hash/Hash.h
    Hash/Sha256.cpp
    Hash/Sha256.h
)

target_include_directories(ModToolSupport PUBLIC ..)
target_include_directories(ModToolSupport SYSTEM PRIVATE ../ThirdParty/nlohmann/include)
target_link_libraries(ModToolSupport PUBLIC ModToolPlatform)
target_compile_features(ModToolSupport PUBLIC cxx_std_20)
set_target_properties(ModToolSupport PROPERTIES CXX_EXTENSIONS NO)

if(WIN32)
    target_compile_definitions(ModToolSupport PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

if(MSVC)
    target_compile_options(ModToolSupport PRIVATE /W4 /permissive- /utf-8)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ModToolSupport PRIVATE -Wall -Wextra -Wpedantic)
endif()
