cmake_minimum_required(VERSION 3.20)
if(DEFINED soloud_SOURCE_DIR)
    set(_SOLOUD_FETCH_DIR "${soloud_SOURCE_DIR}")
else()
    set(_SOLOUD_FETCH_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../vendor/soloud-src")
endif()
project(soloud C CXX)
set(SOLOUD_DIR "${_SOLOUD_FETCH_DIR}")

file(GLOB_RECURSE SOLOUD_SOURCES
    "${SOLOUD_DIR}/src/core/*.cpp"
    "${SOLOUD_DIR}/src/filter/*.cpp"
    "${SOLOUD_DIR}/src/audiosource/**/*.cpp"
    "${SOLOUD_DIR}/src/audiosource/**/*.c"
    "${SOLOUD_DIR}/src/c_api/*.cpp"
)

set(SOLOUD_BACKEND_SOURCES "${SOLOUD_DIR}/src/backend/null/soloud_null.cpp")

add_library(soloud STATIC
    ${SOLOUD_SOURCES}
    ${SOLOUD_BACKEND_SOURCES}
)

target_include_directories(soloud PUBLIC
    ${SOLOUD_DIR}/include
)

target_compile_definitions(soloud PRIVATE WITH_NULL)
