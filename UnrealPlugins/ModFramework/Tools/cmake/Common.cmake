# Copyright (c) 2026 Nelaric Contributors

add_library(ModToolSupport STATIC
    Source/Common/Files/GameModConfig.cpp
    Source/Common/Files/GameModConfig.h
    Source/Common/Files/PathName.cpp
    Source/Common/Files/PathName.h
    Source/Common/Files/ProjectDescriptor.cpp
    Source/Common/Files/ProjectDescriptor.h
    Source/Common/Files/WatchedFiles.cpp
    Source/Common/Files/WatchedFiles.h
    Source/Common/Hash/Hash.cpp
    Source/Common/Hash/Hash.h
    Source/Common/Hash/Sha256.cpp
    Source/Common/Hash/Sha256.h
    Source/Common/HostContentContract.cpp
    Source/Common/HostContentContract.h
)

target_include_directories(ModToolSupport PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Source")
target_include_directories(ModToolSupport SYSTEM PRIVATE ThirdParty/nlohmann/include)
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
