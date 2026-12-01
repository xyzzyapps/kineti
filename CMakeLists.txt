cmake_minimum_required(VERSION 3.20)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
project(kineti C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(KINETI_ENABLE_EXTRA_LIBS "Build extra engine sandbox libraries (GNS/Protobuf, Jolt, Assimp, ozz, Tracy)" OFF)

# Static compilation
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(FLECS_STATIC ON CACHE BOOL "" FORCE)
set(FLECS_SHARED OFF CACHE BOOL "" FORCE)

# Persistence for dependencies
set(FETCHCONTENT_BASE_DIR ${CMAKE_SOURCE_DIR}/vendor)

# Disable tests, demos, and tools for dependencies
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(bullet_build_tests OFF CACHE BOOL "" FORCE)
set(BUILD_BULLET2_DEMOS OFF CACHE BOOL "" FORCE)
set(BUILD_CPU_DEMOS OFF CACHE BOOL "" FORCE)
set(BUILD_OPENGL3_DEMOS OFF CACHE BOOL "" FORCE)
set(BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
set(BUILD_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
set(ASSIMP_NO_EXPORT ON CACHE BOOL "" FORCE)
set(BOX2D_SAMPLES OFF CACHE BOOL "" FORCE)
set(BOX2D_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_UTILS OFF CACHE BOOL "" FORCE)
set(ozz_build_tests OFF CACHE BOOL "" FORCE)
set(ozz_build_samples OFF CACHE BOOL "" FORCE)
set(ozz_build_howtos OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(SKIP_PORTABILITY_TEST ON CACHE BOOL "" FORCE)
set(SKIP_PERFORMANCE_COMPARISON ON CACHE BOOL "" FORCE)
set(JUST_INSTALL_CEREAL ON CACHE BOOL "" FORCE)
set(SOL2_TESTS OFF CACHE BOOL "" FORCE)
set(SOL2_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SOL2_CI OFF CACHE BOOL "" FORCE)

# Output directories
if(EMSCRIPTEN)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/web)
else()
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
endif()

include(FetchContent)

# --- Core Cross-Platform Dependencies ---
if(NOT EMSCRIPTEN)
    FetchContent_Declare(
        SDL2
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-2.30.x
    )
    FetchContent_Declare(
        glew
        URL https://github.com/nigels-com/glew/releases/download/glew-2.2.0/glew-2.2.0.tgz
        SOURCE_SUBDIR build/cmake
    )
endif()

FetchContent_Declare(
    box2d
    GIT_REPOSITORY https://github.com/erincatto/box2d.git
    GIT_TAG v3.0.0
)

FetchContent_Declare(
    flecs
    GIT_REPOSITORY https://github.com/SanderMertens/flecs.git
    GIT_TAG v4.0.0
)

FetchContent_Declare(
    sqlite3
    URL https://www.sqlite.org/2024/sqlite-amalgamation-3450000.zip
)

FetchContent_Declare(
    soloud
    GIT_REPOSITORY https://github.com/jarikomppa/soloud.git
    GIT_TAG master
)

FetchContent_Declare(
    cimgui
    GIT_REPOSITORY https://github.com/cimgui/cimgui.git
    GIT_TAG master
)

FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG master
)

FetchContent_Declare(
    bullet
    GIT_REPOSITORY https://github.com/bulletphysics/bullet3.git
    GIT_TAG 3.25
)

FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG master
)

FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.15.0
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    cereal
    GIT_REPOSITORY https://github.com/USCiLab/cereal.git
    GIT_TAG v1.3.2
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    lua
    URL https://www.lua.org/ftp/lua-5.4.7.tar.gz
)

FetchContent_Declare(
    sol2
    GIT_REPOSITORY https://github.com/ThePhD/sol2.git
    GIT_TAG v3.3.1
    GIT_SHALLOW TRUE
)

if(WIN32 AND NOT EMSCRIPTEN)
    FetchContent_Declare(
        ffmpeg
        URL https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-n8.1-latest-win64-gpl-shared-8.1.zip
    )
endif()

# --- Optional Heavy Sandbox Dependencies (Native Only) ---
if(KINETI_ENABLE_EXTRA_LIBS AND NOT EMSCRIPTEN)
    FetchContent_Declare(
        assimp
        GIT_REPOSITORY https://github.com/assimp/assimp.git
        GIT_TAG v5.3.1
    )
    FetchContent_Declare(
        ozz_animation
        GIT_REPOSITORY https://github.com/guillaumeblanc/ozz-animation.git
        GIT_TAG master
    )
    set(TRACY_ENABLE ON CACHE BOOL "" FORCE)
    set(TRACY_ON_DEMAND ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
        tracy
        GIT_REPOSITORY https://github.com/wolfpld/tracy.git
        GIT_TAG v0.11.1
        GIT_SHALLOW TRUE
    )
    set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
    set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
    set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
    set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
    set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
    set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        JoltPhysics
        GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
        GIT_TAG v5.2.0
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR Build
    )
    set(protobuf_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(protobuf_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(protobuf_BUILD_PROTOC_BINARIES ON CACHE BOOL "" FORCE)
    set(Protobuf_USE_STATIC_LIBS ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
        Protobuf
        GIT_REPOSITORY https://github.com/protocolbuffers/protobuf.git
        GIT_TAG v21.12
        GIT_SHALLOW TRUE
        OVERRIDE_FIND_PACKAGE
    )
    set(BUILD_STATIC_LIB ON CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    if(WIN32)
        set(USE_CRYPTO "BCrypt" CACHE STRING "" FORCE)
        set(USE_CRYPTO25519 "Reference" CACHE STRING "" FORCE)
    endif()
    FetchContent_Declare(
        GameNetworkingSockets
        GIT_REPOSITORY https://github.com/ValveSoftware/GameNetworkingSockets.git
        GIT_TAG v1.4.1
        GIT_SHALLOW TRUE
    )
endif()

message(STATUS "Fetching Kineti dependencies...")
if(NOT EMSCRIPTEN)
    FetchContent_MakeAvailable(SDL2 glew)
endif()
FetchContent_MakeAvailable(box2d flecs sqlite3 soloud cimgui stb bullet glm spdlog nlohmann_json cereal lua)

add_subdirectory(vendor-cmake/lua)
set(LUA_FOUND TRUE CACHE BOOL "" FORCE)
set(LUA_INCLUDE_DIR "${lua_SOURCE_DIR}/src" CACHE PATH "" FORCE)
set(LUA_LIBRARIES lua CACHE STRING "" FORCE)
FetchContent_MakeAvailable(sol2)

if(WIN32 AND NOT EMSCRIPTEN)
    FetchContent_MakeAvailable(ffmpeg)
endif()

if(KINETI_ENABLE_EXTRA_LIBS AND NOT EMSCRIPTEN)
    FetchContent_MakeAvailable(assimp ozz_animation tracy JoltPhysics Protobuf)
    if(NOT COMMAND protobuf_generate_cpp)
        function(protobuf_generate_cpp SRCS HDRS)
            if(NOT ARGN)
                message(SEND_ERROR "Error: protobuf_generate_cpp() called without any proto files")
                return()
            endif()
            set(_srcs)
            set(_hdrs)
            foreach(_proto ${ARGN})
                get_filename_component(_abs_file "${_proto}" ABSOLUTE)
                get_filename_component(_abs_dir "${_abs_file}" DIRECTORY)
                get_filename_component(_basename "${_proto}" NAME_WE)
                set(_cc "${CMAKE_CURRENT_BINARY_DIR}/${_basename}.pb.cc")
                set(_h "${CMAKE_CURRENT_BINARY_DIR}/${_basename}.pb.h")
                list(APPEND _srcs "${_cc}")
                list(APPEND _hdrs "${_h}")
                add_custom_command(
                    OUTPUT "${_cc}" "${_h}"
                    COMMAND protobuf::protoc
                    ARGS --cpp_out "${CMAKE_CURRENT_BINARY_DIR}" -I "${_abs_dir}" "${_abs_file}"
                    DEPENDS "${_abs_file}" protobuf::protoc
                    COMMENT "Running C++ protocol buffer compiler on ${_proto}"
                    VERBATIM
                )
            endforeach()
            set_source_files_properties(${_srcs} ${_hdrs} PROPERTIES GENERATED TRUE)
            set(${SRCS} ${_srcs} PARENT_SCOPE)
            set(${HDRS} ${_hdrs} PARENT_SCOPE)
        endfunction()
    endif()
    FetchContent_MakeAvailable(GameNetworkingSockets)
endif()

# Main executable
add_executable(${PROJECT_NAME}
    src/main.cpp
    src/game.cpp
    src/audio.cpp
    src/db.cpp
    src/net.cpp
    src/video.cpp
    src/ui.cpp
    src/physics_wrapper.cpp
    src/shader.cpp
    src/particles.cpp
    ${sqlite3_SOURCE_DIR}/sqlite3.c
    ${cimgui_SOURCE_DIR}/cimgui.cpp
    ${cimgui_SOURCE_DIR}/imgui/backends/imgui_impl_sdl2.cpp
    ${cimgui_SOURCE_DIR}/imgui/backends/imgui_impl_opengl3.cpp
    ${cimgui_SOURCE_DIR}/imgui/imgui.cpp
    ${cimgui_SOURCE_DIR}/imgui/imgui_draw.cpp
    ${cimgui_SOURCE_DIR}/imgui/imgui_tables.cpp
    ${cimgui_SOURCE_DIR}/imgui/imgui_widgets.cpp
    ${cimgui_SOURCE_DIR}/imgui/imgui_demo.cpp
)

# Include directories
target_include_directories(${PROJECT_NAME} PRIVATE
    src
    include
    ${stb_SOURCE_DIR}
    ${box2d_SOURCE_DIR}/include
    ${flecs_SOURCE_DIR}/include
    ${sqlite3_SOURCE_DIR}
    ${cimgui_SOURCE_DIR}
    ${cimgui_SOURCE_DIR}/imgui
    ${cimgui_SOURCE_DIR}/imgui/backends
    ${bullet_SOURCE_DIR}/src
    ${glm_SOURCE_DIR}
)

if(NOT EMSCRIPTEN)
    target_include_directories(${PROJECT_NAME} PRIVATE ${glew_SOURCE_DIR}/include)
    target_compile_definitions(${PROJECT_NAME} PRIVATE GLEW_STATIC)
endif()

if(WIN32 AND NOT EMSCRIPTEN)
    target_include_directories(${PROJECT_NAME} PRIVATE ${ffmpeg_SOURCE_DIR}/include)
endif()

if(KINETI_ENABLE_EXTRA_LIBS AND NOT EMSCRIPTEN)
    target_include_directories(${PROJECT_NAME} PRIVATE
        ${assimp_SOURCE_DIR}/include
        ${assimp_BINARY_DIR}/include
        ${ozz_animation_SOURCE_DIR}/include
    )
    target_compile_definitions(${PROJECT_NAME} PRIVATE KINETI_HAS_TRACY)
endif()

# Vendor libraries
add_subdirectory(vendor-cmake/soloud)

# Link libraries
target_link_libraries(${PROJECT_NAME} PRIVATE
    box2d
    flecs_static
    soloud
    BulletDynamics
    BulletCollision
    LinearMath
    spdlog::spdlog
    nlohmann_json::nlohmann_json
    cereal::cereal
    lua
    sol2::sol2
)

if(NOT EMSCRIPTEN)
    target_link_libraries(${PROJECT_NAME} PRIVATE
        SDL2::SDL2-static
        SDL2::SDL2main
        glew_s
    )
endif()

if(KINETI_ENABLE_EXTRA_LIBS AND NOT EMSCRIPTEN)
    target_link_libraries(${PROJECT_NAME} PRIVATE
        assimp::assimp
        ozz_animation
        GameNetworkingSockets::GameNetworkingSockets_s
        Tracy::TracyClient
        Jolt
    )
endif()

if(EMSCRIPTEN)
    set(BOX2D_ENABLE_SIMD OFF CACHE BOOL "" FORCE)
    set(FLECS_NO_HTTP ON)
    set_target_properties(${PROJECT_NAME} PROPERTIES
        OUTPUT_NAME "index"
        SUFFIX ".html"
    )
    target_compile_definitions(${PROJECT_NAME} PRIVATE
        flecs_STATIC
        FLECS_NO_CPP
    )
    target_compile_options(${PROJECT_NAME} PRIVATE
        -sUSE_SDL=2
        -Wno-missing-field-initializers
        -O2
    )
    target_link_options(${PROJECT_NAME} PRIVATE
        -sUSE_SDL=2
        -sMAX_WEBGL_VERSION=2
        -sFULL_ES3=1
        -sALLOW_MEMORY_GROWTH=1
        -sASSERTIONS=0
        "--shell-file=${CMAKE_SOURCE_DIR}/web/shell.html"
    )
elseif(WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE
        ${ffmpeg_SOURCE_DIR}/lib/avcodec.lib
        ${ffmpeg_SOURCE_DIR}/lib/avformat.lib
        ${ffmpeg_SOURCE_DIR}/lib/avutil.lib
        ${ffmpeg_SOURCE_DIR}/lib/swscale.lib
        opengl32
        ws2_32
        winmm
        gdi32
        ole32
        oleaut32
        imm32
        version
        setupapi
        uuid
    )
    if(KINETI_ENABLE_EXTRA_LIBS)
        target_link_libraries(${PROJECT_NAME} PRIVATE bcrypt crypt32)
    endif()
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${ffmpeg_SOURCE_DIR}/bin
            $<TARGET_FILE_DIR:${PROJECT_NAME}>
    )
else()
    target_link_libraries(${PROJECT_NAME} PRIVATE
        GL
        dl
        pthread
    )
    target_compile_definitions(${PROJECT_NAME} PRIVATE _GNU_SOURCE)
    target_compile_options(${PROJECT_NAME} PRIVATE -fPIC)
endif()

# Assets
if(NOT EMSCRIPTEN)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/assets
            $<TARGET_FILE_DIR:${PROJECT_NAME}>/assets
    )
endif()
