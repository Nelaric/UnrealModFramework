# Copyright (c) 2026 Nelaric Contributors
cmake_minimum_required(VERSION 3.24)
project(ModA LANGUAGES CXX)

find_path(UMF_SDK_HEADERS UnitTests.modextensionsabi.h REQUIRED)
add_library(ModA SHARED ModA.cpp)
target_include_directories(ModA PRIVATE "${UMF_SDK_HEADERS}")
target_compile_features(ModA PRIVATE cxx_std_20)
set_target_properties(ModA PROPERTIES CXX_VISIBILITY_PRESET hidden)
if(APPLE)
    target_link_options(ModA PRIVATE "-Wl,-undefined,error")
elseif(UNIX)
    target_link_options(ModA PRIVATE "-Wl,-z,defs")
endif()
