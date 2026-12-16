# Apply PATCH_FILE to the git checkout in the current folder, one time.
# Used as a FetchContent PATCH_COMMAND. If the patch is already applied (a second
# configure on the same checkout), do nothing. If it neither applies nor is applied, fail.
#
# cmake -DGIT_EXECUTABLE=<git> -DPATCH_FILE=<file> -P apply_patch.cmake

execute_process(
    COMMAND ${GIT_EXECUTABLE} apply --reverse --check --ignore-whitespace ${PATCH_FILE}
    RESULT_VARIABLE already_applied
    OUTPUT_QUIET ERROR_QUIET
)

if(already_applied EQUAL 0)
    message(STATUS "Patch already applied: ${PATCH_FILE}")
    return()
endif()

execute_process(
    COMMAND ${GIT_EXECUTABLE} apply --ignore-whitespace ${PATCH_FILE}
    RESULT_VARIABLE result
)

if(NOT result EQUAL 0)
    message(FATAL_ERROR "Cannot apply ${PATCH_FILE}. Check that it matches the pinned commit.")
endif()

message(STATUS "Applied patch: ${PATCH_FILE}")
