# Copyright (c) 2026 Nelaric Contributors
cmake_minimum_required(VERSION 3.20)
project(TestMod LANGUAGES CXX)

# Build only the running Game's payload against its generated extension contract.
add_library(Extension SHARED "${MOD_NAME}/Native/${MOD_NAME}.cpp")
target_compile_features(Extension PRIVATE cxx_std_17)
target_include_directories(Extension PRIVATE "${MOD_SDK}")
set_target_properties(Extension PROPERTIES
    PREFIX ""
    CXX_VISIBILITY_PRESET hidden
    MSVC_RUNTIME_LIBRARY MultiThreaded
    LIBRARY_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
)
