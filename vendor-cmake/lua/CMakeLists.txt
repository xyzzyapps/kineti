cmake_minimum_required(VERSION 3.20)
if(DEFINED lua_SOURCE_DIR)
    set(_LUA_FETCH_DIR "${lua_SOURCE_DIR}")
else()
    set(_LUA_FETCH_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../vendor/lua-src")
endif()
project(lua C)
set(LUA_DIR "${_LUA_FETCH_DIR}")

file(GLOB LUA_SOURCES "${LUA_DIR}/src/*.c")
list(FILTER LUA_SOURCES EXCLUDE REGEX ".*[/\\\\](lua|luac|onelua)\\.c$")

add_library(lua STATIC ${LUA_SOURCES})

target_include_directories(lua PUBLIC
    ${LUA_DIR}/src
)

if(NOT WIN32)
    target_compile_definitions(lua PUBLIC LUA_USE_POSIX)
endif()
