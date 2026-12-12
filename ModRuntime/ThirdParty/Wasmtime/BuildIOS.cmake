# Copyright (c) 2026 Nelaric Contributors
#
# Setup.cmake includes this file only when a device archive must be built.
# Resolve the device tools before downloading the vendored Wasmtime source.

if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    message(FATAL_ERROR "Preparing IOS-arm64 requires macOS, Xcode and the iPhoneOS SDK. "
        "Use WASMTIME_ROOT for an existing device C API.")
endif()
find_program(xcrun xcrun REQUIRED)
find_program(rustup rustup REQUIRED)
execute_process(COMMAND "${xcrun}" --sdk iphoneos --show-sdk-path
    OUTPUT_VARIABLE ios_sdk OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(NOT IS_DIRECTORY "${ios_sdk}")
    message(FATAL_ERROR "Xcode did not provide the iPhoneOS device SDK: ${ios_sdk}")
endif()
foreach(tool IN ITEMS clang ar)
    execute_process(COMMAND "${xcrun}" --sdk iphoneos --find "${tool}"
        OUTPUT_VARIABLE ios_${tool} OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
endforeach()

# @pre source is the freshly extracted SHA-256-pinned release with vendored dependencies.
# @failure A toolchain or Cargo failure leaves the installed package untouched.
function(build_ios_api source payload)
    set(triple aarch64-apple-ios)
    set(toolchain 1.95.0)
    set(build "${source}/target")
    set(release "${build}/${triple}/release")
    message(STATUS "Building the Wasmtime C API for ${triple} with Rust ${toolchain} and ${ios_sdk}")

    # rustc and cc select the SDK via xcrun for each target. An inherited SDKROOT
    # can redirect host build scripts or device objects to a simulator SDK.
    execute_process(
        WORKING_DIRECTORY "${source}"
        COMMAND "${CMAKE_COMMAND}" -E env --unset=SDKROOT --unset=RUSTFLAGS --unset=CARGO_ENCODED_RUSTFLAGS
            "CARGO_HOME=${source}/cargo-home"
            "CARGO_PROFILE_RELEASE_DEBUG=0"
            "CARGO_PROFILE_RELEASE_STRIP=debuginfo"
            "CARGO_PROFILE_RELEASE_PANIC=abort"
            "IPHONEOS_DEPLOYMENT_TARGET=15.0"
            "CC_aarch64_apple_ios=${ios_clang}"
            "AR_aarch64_apple_ios=${ios_ar}"
            "CARGO_TARGET_AARCH64_APPLE_IOS_LINKER=${ios_clang}"
            "${rustup}" run "${toolchain}" cargo rustc --frozen --release
            --package wasmtime-c-api --lib --crate-type staticlib
            --target "${triple}" --target-dir "${build}"
            --no-default-features --features cranelift,pulley
        RESULT_VARIABLE result)
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "Wasmtime IOS-arm64 build failed. Rust ${toolchain} with the ${triple} "
            "standard library and an active Xcode iPhoneOS SDK are required.")
    endif()

    # The C API build script installs the complete headers, including conf.h
    # generated from this exact Cargo feature set, into its target OUT_DIR.
    file(GLOB headers "${release}/build/wasmtime-c-api-impl-*/out/include")
    list(LENGTH headers count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "Expected one generated Wasmtime C API include directory in ${release}/build")
    endif()
    file(COPY "${headers}" "${source}/LICENSE" DESTINATION "${payload}")
    file(COPY "${release}/libwasmtime.a" DESTINATION "${payload}/lib")
endfunction()
