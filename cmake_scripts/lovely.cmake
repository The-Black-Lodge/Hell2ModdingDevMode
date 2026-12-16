# Dev mode: lovely-lib is always built from source with cmake_scripts/patches/lovely-lib-dev-mode.patch
# (lovely_init_with_local_mods, a RwLock around the patch table, and a safe second init).
# A prebuilt lovely_lib.lib would not have the patch, so this file no longer looks for one.
# When you move the lovely-lib pin below, check that the patch still applies.

message(STATUS "Checking for rustup installation...")
find_program(RUSTUP_EXECUTABLE rustup)
if(NOT RUSTUP_EXECUTABLE)
    message(STATUS "Couldn't find rustup, checking directly for rustc instead...")
    find_program(RUSTC_EXECUTABLE rustc)
    if(NOT RUSTC_EXECUTABLE)
        message(FATAL_ERROR "Please make sure rust compiler is correctly installed")
    endif()
endif()

find_package(Git REQUIRED)

include(FetchContent)
# Corrosion is a tool for integrating Rust into an existing CMake project
FetchContent_Declare(
    corrosion
    GIT_REPOSITORY https://github.com/corrosion-rs/corrosion.git
    GIT_TAG v0.6
)

FetchContent_Declare(
    lovely_lib
    GIT_REPOSITORY https://github.com/xiaoxiao921/lovely-lib.git
    GIT_TAG 19f5a98430bd09a6a0e337cd9e62d189b9c43f6a
    PATCH_COMMAND ${CMAKE_COMMAND}
        -DGIT_EXECUTABLE=${GIT_EXECUTABLE}
        -DPATCH_FILE=${CMAKE_CURRENT_LIST_DIR}/patches/lovely-lib-dev-mode.patch
        -P ${CMAKE_CURRENT_LIST_DIR}/apply_patch.cmake
)
FetchContent_MakeAvailable(corrosion lovely_lib)

corrosion_import_crate(MANIFEST_PATH ${lovely_lib_SOURCE_DIR}/Cargo.toml)
set(LOVELY_LIB "lovely_lib")
