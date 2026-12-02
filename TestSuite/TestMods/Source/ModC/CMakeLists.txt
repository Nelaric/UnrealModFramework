# Copyright (c) 2026 Nelaric Contributors
cmake_minimum_required(VERSION 3.24)
project(ModC LANGUAGES CXX)

find_path(UMF_SDK_HEADERS UnitTests.modextensionsabi.h REQUIRED)
add_library(ModC SHARED ModC.cpp)
target_include_directories(ModC PRIVATE "${UMF_SDK_HEADERS}")
target_compile_features(ModC PRIVATE cxx_std_20)
set_target_properties(ModC PROPERTIES CXX_VISIBILITY_PRESET hidden)
if(APPLE)
    target_link_options(ModC PRIVATE "-Wl,-undefined,error")
elseif(UNIX)
    target_link_options(ModC PRIVATE "-Wl,-z,defs")
endif()
