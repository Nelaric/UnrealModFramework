# Copyright (c) 2026 Nelaric Contributors
cmake_minimum_required(VERSION 3.24)
project(ModB LANGUAGES CXX)

find_path(UMF_SDK_HEADERS UnitTests.modextensionsabi.h REQUIRED)
add_library(ModB SHARED ModB.cpp)
target_include_directories(ModB PRIVATE "${UMF_SDK_HEADERS}")
target_compile_features(ModB PRIVATE cxx_std_20)
set_target_properties(ModB PROPERTIES CXX_VISIBILITY_PRESET hidden)
if(APPLE)
    target_link_options(ModB PRIVATE "-Wl,-undefined,error")
elseif(UNIX)
    target_link_options(ModB PRIVATE "-Wl,-z,defs")
endif()
