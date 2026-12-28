# Builds the vendored TinyASR static library. The source hash lets a restored
# CI cache / checkout with fresh mtimes skip cargo when nothing actually changed.
foreach(var CARGO MANIFEST TARGET_DIR LIBRARY STAMP SRC_ROOT)
    if(NOT DEFINED ${var} OR "${${var}}" STREQUAL "")
        message(FATAL_ERROR "BuildTinyAsr.cmake: ${var} is required")
    endif()
endforeach()

file(GLOB_RECURSE tinyasr_sources RELATIVE "${SRC_ROOT}" "${SRC_ROOT}/src/*.rs")
list(APPEND tinyasr_sources Cargo.toml Cargo.lock)
list(SORT tinyasr_sources)

string(SHA256 hash "")
foreach(rel IN LISTS tinyasr_sources)
    set(path "${SRC_ROOT}/${rel}")
    if(EXISTS "${path}")
        file(SHA256 "${path}" file_hash)
        string(APPEND hash "${rel}:${file_hash}\n")
    endif()
endforeach()

set(saved_hash "")
if(EXISTS "${STAMP}")
    file(READ "${STAMP}" saved_hash)
endif()

if(EXISTS "${LIBRARY}" AND "${saved_hash}" STREQUAL "${hash}")
    message(STATUS "TinyASR: up to date (source hash unchanged)")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E touch "${STAMP}")
    return()
endif()

find_program(CMAKE_COMMAND_PATH NAMES cmake)
execute_process(
    COMMAND "${CARGO}" build --release --features c-api
            --manifest-path "${MANIFEST}"
            --target-dir "${TARGET_DIR}"
    WORKING_DIRECTORY "${SRC_ROOT}"
    RESULT_VARIABLE result
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "TinyASR cargo build failed with exit code ${result}")
endif()

if(NOT EXISTS "${LIBRARY}")
    message(FATAL_ERROR "TinyASR built but library is missing: ${LIBRARY}")
endif()

get_filename_component(stamp_dir "${STAMP}" DIRECTORY)
file(MAKE_DIRECTORY "${stamp_dir}")
file(WRITE "${STAMP}" "${hash}")
