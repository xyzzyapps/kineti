cmake_minimum_required(VERSION 3.20)
project(tbox C)

set(TBOX_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../vendor/tbox-src)

file(GLOB_RECURSE TBOX_SOURCES 
    "${TBOX_DIR}/src/tbox/*.c"
)

# Filter out non-windows platform files
foreach(src ${TBOX_SOURCES})
    if(src MATCHES "platform/" AND NOT src MATCHES "platform/windows/" AND NOT src MATCHES "platform/platform.c")
        list(REMOVE_ITEM TBOX_SOURCES ${src})
    endif()
endforeach()

add_library(tbox STATIC ${TBOX_SOURCES})

target_include_directories(tbox PUBLIC 
    ${TBOX_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR} # for tbox.config.h
)

target_compile_definitions(tbox PRIVATE TB_CONFIG_OS_WINDOWS)
target_link_libraries(tbox PUBLIC ws2_32 mswsock user32)
