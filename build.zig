const std = @import("std");

fn hasExtension(name: []const u8, exts: []const []const u8) bool {
    for (exts) |ext| {
        if (std.mem.endsWith(u8, name, ext)) return true;
    }
    return false;
}

fn collectFiles(
    b: *std.Build,
    sub_path: []const u8,
    exts: []const []const u8,
    recursive: bool,
) []const []const u8 {
    const allocator = b.allocator;
    const io = b.graph.io;

    var files: std.ArrayList([]const u8) = .empty;
    var dir = b.build_root.handle.openDir(io, sub_path, .{ .iterate = true }) catch |err| {
        std.debug.panic("Failed to open directory '{s}': {}", .{ sub_path, err });
    };
    defer dir.close(io);

    if (recursive) {
        var walker = dir.walk(allocator) catch @panic("OOM");
        defer walker.deinit();
        while (walker.next(io) catch @panic("walk error")) |entry| {
            if (entry.kind != .file) continue;
            if (!hasExtension(entry.basename, exts)) continue;
            const norm = allocator.dupe(u8, entry.path) catch @panic("OOM");
            for (norm) |*c| {
                if (c.* == '\\') c.* = '/';
            }
            files.append(allocator, norm) catch @panic("OOM");
        }
    } else {
        var it = dir.iterate();
        while (it.next(io) catch @panic("iterate error")) |entry| {
            if (entry.kind != .file) continue;
            if (!hasExtension(entry.name, exts)) continue;
            files.append(allocator, allocator.dupe(u8, entry.name) catch @panic("OOM")) catch @panic("OOM");
        }
    }
    return files.toOwnedSlice(allocator) catch @panic("OOM");
}

const LibCtx = struct {
    b: *std.Build,
    target: std.Build.ResolvedTarget,
    optimize: std.builtin.OptimizeMode,
    is_wasm: bool,
    emsdk_root: []const u8,

    fn configureModule(self: LibCtx, m: *std.Build.Module, is_cpp: bool) void {
        if (self.is_wasm) {
            if (is_cpp) {
                m.addIncludePath(.{
                    .cwd_relative = self.b.fmt("{s}/upstream/emscripten/cache/sysroot/include/c++/v1", .{self.emsdk_root}),
                });
            }
            m.addIncludePath(.{
                .cwd_relative = self.b.fmt("{s}/upstream/emscripten/cache/sysroot/include/compat", .{self.emsdk_root}),
            });
            m.addIncludePath(.{
                .cwd_relative = self.b.fmt("{s}/upstream/emscripten/cache/sysroot/include", .{self.emsdk_root}),
            });
            m.addIncludePath(.{
                .cwd_relative = self.b.fmt("{s}/upstream/emscripten/cache/sysroot/include/SDL2", .{self.emsdk_root}),
            });
        }
    }

    fn makeCStaticLib(self: LibCtx, name: []const u8) *std.Build.Step.Compile {
        const mod = self.b.createModule(.{
            .target = self.target,
            .optimize = self.optimize,
            .link_libc = !self.is_wasm,
        });
        self.configureModule(mod, false);
        return self.b.addLibrary(.{
            .linkage = .static,
            .name = name,
            .root_module = mod,
        });
    }

    fn makeCppStaticLib(self: LibCtx, name: []const u8) *std.Build.Step.Compile {
        const mod = self.b.createModule(.{
            .target = self.target,
            .optimize = self.optimize,
            .link_libc = !self.is_wasm,
            .link_libcpp = !self.is_wasm,
        });
        self.configureModule(mod, true);
        return self.b.addLibrary(.{
            .linkage = .static,
            .name = name,
            .root_module = mod,
        });
    }
};

const CommonLibs = struct {
    flecs: *std.Build.Step.Compile,
    sqlite3: *std.Build.Step.Compile,
    box2d: *std.Build.Step.Compile,
    bullet: *std.Build.Step.Compile,
    soloud: *std.Build.Step.Compile,
    imgui: *std.Build.Step.Compile,
};

fn buildCommonLibs(ctx: LibCtx) CommonLibs {
    const b = ctx.b;

    // --- Flecs (static amalgamation) ---
    const flecs = ctx.makeCStaticLib("flecs");
    flecs.root_module.addIncludePath(b.path("vendor/flecs-src/include"));
    const flecs_flags: []const []const u8 = if (ctx.is_wasm) &.{
        "-std=gnu11",
        "-Dflecs_STATIC",
        "-DFLECS_CUSTOM_BUILD",
        "-DFLECS_SYSTEM",
        "-DFLECS_PIPELINE",
        "-DFLECS_MODULE",
        "-DFLECS_OS_API_IMPL",
        "-Wno-everything",
    } else &.{
        "-std=gnu11",
        "-Dflecs_STATIC",
        "-Wno-everything",
    };
    flecs.root_module.addCSourceFile(.{
        .file = b.path("vendor/flecs-src/flecs.c"),
        .flags = flecs_flags,
    });

    // --- SQLite3 ---
    const sqlite3 = ctx.makeCStaticLib("sqlite3");
    sqlite3.root_module.addIncludePath(b.path("vendor/sqlite3-src"));
    sqlite3.root_module.addCSourceFile(.{
        .file = b.path("vendor/sqlite3-src/sqlite3.c"),
        .flags = &.{ "-std=gnu11", "-Wno-everything" },
    });

    // --- Box2D 3.0 ---
    const box2d = ctx.makeCStaticLib("box2d");
    box2d.root_module.addIncludePath(b.path("vendor/box2d-src/include"));
    box2d.root_module.addIncludePath(b.path("vendor/box2d-src/src"));
    box2d.root_module.addIncludePath(b.path("vendor/box2d-src/extern/simde"));
    box2d.root_module.addCSourceFiles(.{
        .root = b.path("vendor/box2d-src/src"),
        .files = collectFiles(b, "vendor/box2d-src/src", &.{".c"}, false),
        .flags = &.{ "-std=c17", "-Wno-everything" },
    });

    // --- Bullet Physics 3.25 ---
    const bullet = ctx.makeCppStaticLib("bullet");
    bullet.root_module.addIncludePath(b.path("vendor/bullet-src/src"));
    const bullet_flags: []const []const u8 = if (ctx.is_wasm)
        &.{ "-std=c++17", "-fno-exceptions", "-Wno-everything" }
    else
        &.{ "-std=c++17", "-Wno-everything" };
    for ([_][]const u8{
        "vendor/bullet-src/src/LinearMath",
        "vendor/bullet-src/src/BulletCollision",
        "vendor/bullet-src/src/BulletDynamics",
    }) |dir_path| {
        bullet.root_module.addCSourceFiles(.{
            .root = b.path(dir_path),
            .files = collectFiles(b, dir_path, &.{".cpp"}, true),
            .flags = bullet_flags,
        });
    }

    // --- SoLoud (NULLDRIVER + Kineti SDL2 audio mixer/capture) ---
    const soloud = ctx.makeCppStaticLib("soloud");
    soloud.root_module.addIncludePath(b.path("vendor/soloud-src/include"));
    const soloud_cpp_flags: []const []const u8 = if (ctx.is_wasm)
        &.{ "-std=c++17", "-fno-exceptions", "-DWITH_NULL", "-Wno-everything" }
    else
        &.{ "-std=c++17", "-DWITH_NULL", "-Wno-everything" };
    const soloud_c_flags: []const []const u8 = &.{ "-std=gnu11", "-DWITH_NULL", "-Wno-everything" };
    soloud.root_module.addCSourceFiles(.{
        .root = b.path("vendor/soloud-src/src/core"),
        .files = collectFiles(b, "vendor/soloud-src/src/core", &.{".cpp"}, false),
        .flags = soloud_cpp_flags,
    });
    soloud.root_module.addCSourceFiles(.{
        .root = b.path("vendor/soloud-src/src/audiosource/wav"),
        .files = collectFiles(b, "vendor/soloud-src/src/audiosource/wav", &.{".cpp"}, false),
        .flags = soloud_cpp_flags,
    });
    soloud.root_module.addCSourceFiles(.{
        .root = b.path("vendor/soloud-src/src/audiosource/wav"),
        .files = collectFiles(b, "vendor/soloud-src/src/audiosource/wav", &.{".c"}, false),
        .flags = soloud_c_flags,
    });
    soloud.root_module.addCSourceFile(.{
        .file = b.path("vendor/soloud-src/src/backend/null/soloud_null.cpp"),
        .flags = soloud_cpp_flags,
    });

    // --- Dear ImGui ---
    const imgui = ctx.makeCppStaticLib("imgui");
    imgui.root_module.addIncludePath(b.path("vendor/cimgui-src/imgui"));
    imgui.root_module.addIncludePath(b.path("vendor/cimgui-src/imgui/backends"));
    if (!ctx.is_wasm) {
        imgui.root_module.addIncludePath(b.path("vendor/sdl2-src/include"));
    }
    const imgui_flags: []const []const u8 = if (ctx.is_wasm) &.{
        "-std=c++17",
        "-fno-exceptions",
        "-DIMGUI_IMPL_OPENGL_ES3",
        "-Wno-everything",
    } else &.{
        "-std=c++17",
        "-Wno-everything",
    };
    imgui.root_module.addCSourceFiles(.{
        .root = b.path("vendor/cimgui-src/imgui"),
        .files = &.{
            "imgui.cpp",
            "imgui_draw.cpp",
            "imgui_tables.cpp",
            "imgui_widgets.cpp",
            "imgui_demo.cpp",
            "backends/imgui_impl_sdl2.cpp",
            "backends/imgui_impl_opengl3.cpp",
        },
        .flags = imgui_flags,
    });

    return .{
        .flecs = flecs,
        .sqlite3 = sqlite3,
        .box2d = box2d,
        .bullet = bullet,
        .soloud = soloud,
        .imgui = imgui,
    };
}

// ---------------------------------------------------------------------------
// Quake example libraries: Jolt Physics, ozz-animation (runtime / offline) and
// Assimp (glTF 2.0 importer, native-only tool).
// ---------------------------------------------------------------------------
fn concatFlags(b: *std.Build, parts: []const []const []const u8) []const []const u8 {
    return std.mem.concat(b.allocator, []const u8, parts) catch @panic("OOM");
}

/// Compile definitions that MUST be identical for the Jolt library and every
/// translation unit that includes Jolt headers (otherwise ABI mismatch).
fn joltDefines(ctx: LibCtx) []const []const u8 {
    return if (ctx.optimize == .Debug) &.{"-DJPH_ENABLE_ASSERTS"} else &.{};
}

/// Compile definitions shared by ozz and its consumers.
fn ozzDefines(ctx: LibCtx) []const []const u8 {
    return if (ctx.is_wasm) &.{"-DOZZ_BUILD_SIMD_REF"} else &.{};
}

fn buildJolt(ctx: LibCtx) *std.Build.Step.Compile {
    const b = ctx.b;
    const lib = ctx.makeCppStaticLib("jolt");
    lib.root_module.addIncludePath(b.path("vendor/joltphysics-src"));
    const base: []const []const u8 = if (ctx.is_wasm)
        &.{ "-std=c++17", "-fno-exceptions", "-include", "vendor-config/jolt_wasm_prefix.h", "-Wno-everything" }
    else
        &.{ "-std=c++17", "-Wno-everything" };
    lib.root_module.addCSourceFiles(.{
        .root = b.path("vendor/joltphysics-src/Jolt"),
        .files = collectFiles(b, "vendor/joltphysics-src/Jolt", &.{".cpp"}, true),
        .flags = concatFlags(b, &.{ base, joltDefines(ctx) }),
    });
    return lib;
}

fn buildOzzRuntime(ctx: LibCtx) *std.Build.Step.Compile {
    const b = ctx.b;
    const lib = ctx.makeCppStaticLib("ozz_runtime");
    lib.root_module.addIncludePath(b.path("vendor/ozz_animation-src/include"));
    lib.root_module.addIncludePath(b.path("vendor/ozz_animation-src/src"));
    lib.root_module.addIncludePath(b.path("vendor/ozz_animation-src"));
    const base: []const []const u8 = if (ctx.is_wasm)
        &.{ "-std=c++17", "-fno-exceptions", "-Wno-everything" }
    else
        &.{ "-std=c++17", "-Wno-everything" };
    const flags = concatFlags(b, &.{ base, ozzDefines(ctx) });
    for ([_]struct { dir: []const u8, rec: bool }{
        .{ .dir = "vendor/ozz_animation-src/src/base", .rec = true },
        .{ .dir = "vendor/ozz_animation-src/src/animation/runtime", .rec = false },
        .{ .dir = "vendor/ozz_animation-src/src/geometry/runtime", .rec = false },
    }) |entry| {
        lib.root_module.addCSourceFiles(.{
            .root = b.path(entry.dir),
            .files = collectFiles(b, entry.dir, &.{".cc"}, entry.rec),
            .flags = flags,
        });
    }
    return lib;
}

fn buildOzzOffline(ctx: LibCtx) *std.Build.Step.Compile {
    const b = ctx.b;
    const lib = ctx.makeCppStaticLib("ozz_offline");
    lib.root_module.addIncludePath(b.path("vendor/ozz_animation-src/include"));
    lib.root_module.addIncludePath(b.path("vendor/ozz_animation-src/src"));
    lib.root_module.addIncludePath(b.path("vendor/ozz_animation-src"));
    lib.root_module.addCSourceFiles(.{
        .root = b.path("vendor/ozz_animation-src/src/animation/offline"),
        .files = collectFiles(b, "vendor/ozz_animation-src/src/animation/offline", &.{".cc"}, false),
        .flags = concatFlags(b, &.{ &.{ "-std=c++17", "-Wno-everything" }, ozzDefines(ctx) }),
    });
    return lib;
}

/// Assimp built as a minimal glTF 2.0-only importer (no exporters). Native only.
fn buildAssimp(ctx: LibCtx) *std.Build.Step.Compile {
    const b = ctx.b;
    const lib = ctx.makeCppStaticLib("assimp");
    const m = lib.root_module;
    for ([_][]const u8{
        "vendor-config/assimp",
        "vendor-config/zlib",
        "vendor/assimp-src/include",
        "vendor/assimp-src",
        "vendor/assimp-src/code",
        "vendor/assimp-src/contrib/rapidjson/include",
        "vendor/assimp-src/contrib/pugixml/src",
        "vendor/assimp-src/contrib/zlib",
        "vendor/assimp-src/contrib/unzip",
        "vendor/assimp-src/contrib/utf8cpp/source",
        "vendor/assimp-src/contrib/stb",
    }) |inc| m.addIncludePath(b.path(inc));

    const disabled = [_][]const u8{
        "3D",   "3DS",   "3MF",     "AC",      "AMF",  "ASE",  "ASSBIN",  "B3D",   "BLEND", "BVH",
        "C4D",  "COB",   "COLLADA", "CSM",     "DXF",  "FBX",  "GLTF1",   "HMP",   "IFC",   "IQM",
        "IRR",  "IRRMESH", "LWO",   "LWS",     "M3D",  "MD2",  "MD3",     "MD5",   "MDC",   "MDL",
        "MMD",  "MS3D",  "NDO",     "NFF",     "OBJ",  "OFF",  "OGRE",    "OPENGEX", "PLY", "Q3BSP",
        "Q3D",  "RAW",   "SIB",     "SMD",     "STEP", "STL",  "TERRAGEN", "X",    "X3D",   "XGL",
    };
    var flag_list: std.ArrayList([]const u8) = .empty;
    flag_list.appendSlice(b.allocator, &.{
        "-std=c++17",
        "-Wno-everything",
        "-DASSIMP_BUILD_NO_EXPORT",
        "-DRAPIDJSON_HAS_STDSTRING=1",
        "-DOPENDDL_STATIC_LIBARY",
        "-D_CRT_SECURE_NO_WARNINGS",
    }) catch @panic("OOM");
    for (disabled) |name| {
        flag_list.append(b.allocator, b.fmt("-DASSIMP_BUILD_NO_{s}_IMPORTER", .{name})) catch @panic("OOM");
    }
    const cpp_flags = flag_list.toOwnedSlice(b.allocator) catch @panic("OOM");

    for ([_][]const u8{
        "vendor/assimp-src/code/Common",
        "vendor/assimp-src/code/CApi",
        "vendor/assimp-src/code/Material",
        "vendor/assimp-src/code/PostProcessing",
        "vendor/assimp-src/code/Geometry",
    }) |dir| {
        m.addCSourceFiles(.{
            .root = b.path(dir),
            .files = collectFiles(b, dir, &.{".cpp"}, false),
            .flags = cpp_flags,
        });
    }
    m.addCSourceFile(.{ .file = b.path("vendor/assimp-src/code/AssetLib/glTF2/glTF2Importer.cpp"), .flags = cpp_flags });
    m.addCSourceFile(.{ .file = b.path("vendor/assimp-src/code/AssetLib/glTF/glTFCommon.cpp"), .flags = cpp_flags });
    m.addCSourceFile(.{ .file = b.path("vendor/assimp-src/contrib/pugixml/src/pugixml.cpp"), .flags = cpp_flags });

    const c_flags: []const []const u8 = &.{ "-std=gnu11", "-Wno-everything", "-DNOCRYPT" };
    for ([_][]const u8{
        "adler32", "compress", "crc32",  "deflate", "infback", "inffast",
        "inflate", "inftrees", "trees",  "uncompr", "zutil",
    }) |z| {
        m.addCSourceFile(.{ .file = b.path(b.fmt("vendor/assimp-src/contrib/zlib/{s}.c", .{z})), .flags = c_flags });
    }
    m.addCSourceFile(.{ .file = b.path("vendor/assimp-src/contrib/unzip/unzip.c"), .flags = c_flags });
    m.addCSourceFile(.{ .file = b.path("vendor/assimp-src/contrib/unzip/ioapi.c"), .flags = c_flags });
    return lib;
}

fn addKinetiEngineIncludes(m: *std.Build.Module, b: *std.Build, is_wasm: bool) void {
    // Pong example headers/sources live under include/pong and src/pong.
    m.addIncludePath(b.path("include/pong"));
    m.addIncludePath(b.path("src/pong"));
    m.addIncludePath(b.path("vendor/glm-src"));
    m.addIncludePath(b.path("vendor/stb-src"));
    m.addIncludePath(b.path("vendor/spdlog-src/include"));
    m.addIncludePath(b.path("vendor/flecs-src/include"));
    m.addIncludePath(b.path("vendor/box2d-src/include"));
    m.addIncludePath(b.path("vendor/sqlite3-src"));
    m.addIncludePath(b.path("vendor/soloud-src/include"));
    m.addIncludePath(b.path("vendor/cimgui-src/imgui"));
    m.addIncludePath(b.path("vendor/cimgui-src/imgui/backends"));
    m.addIncludePath(b.path("vendor/bullet-src/src"));
    if (!is_wasm) {
        m.addIncludePath(b.path("vendor/sdl2-src/include"));
        m.addIncludePath(b.path("vendor/glew-src/include"));
    }
}

fn addQuakeIncludes(m: *std.Build.Module, b: *std.Build, is_wasm: bool) void {
    m.addIncludePath(b.path("src/quake"));
    m.addIncludePath(b.path("vendor/joltphysics-src"));
    m.addIncludePath(b.path("vendor/ozz_animation-src/include"));
    m.addIncludePath(b.path("vendor/nlohmann_json-src/include"));
    m.addIncludePath(b.path("vendor/glm-src"));
    m.addIncludePath(b.path("vendor/stb-src"));
    m.addIncludePath(b.path("vendor/spdlog-src/include"));
    m.addIncludePath(b.path("vendor/flecs-src/include"));
    m.addIncludePath(b.path("vendor/soloud-src/include"));
    m.addIncludePath(b.path("vendor/cimgui-src/imgui"));
    m.addIncludePath(b.path("vendor/cimgui-src/imgui/backends"));
    if (!is_wasm) {
        m.addIncludePath(b.path("vendor/sdl2-src/include"));
        m.addIncludePath(b.path("vendor/glew-src/include"));
    }
}

fn linkNativeSystemLibs(m: *std.Build.Module, is_windows: bool) void {
    if (is_windows) {
        for ([_][]const u8{
            "opengl32", "ws2_32", "winmm",   "gdi32",   "user32",  "kernel32", "ole32",
            "oleaut32", "imm32",  "version", "setupapi", "uuid",    "advapi32", "shell32",
            "dinput8",  "cfgmgr32", "dxguid",
        }) |sys_lib| m.linkSystemLibrary(sys_lib, .{});
    } else {
        for ([_][]const u8{ "GL", "dl", "pthread" }) |sys_lib| m.linkSystemLibrary(sys_lib, .{});
    }
}

pub fn build(b: *std.Build) void {    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const is_windows = target.result.os.tag == .windows;
    const emsdk_root = b.option(
        []const u8,
        "emsdk",
        "Path to Emscripten SDK root (used by `zig build wasm`)",
    ) orelse "C:/Users/manic/Documents/dev-apps/emsdk";

    // =========================================================================
    // 1. Native Desktop Target (Zig CC, zero MSVC, zero CMake)
    // =========================================================================
    const native_ctx = LibCtx{
        .b = b,
        .target = target,
        .optimize = optimize,
        .is_wasm = false,
        .emsdk_root = emsdk_root,
    };

    const sdl2 = native_ctx.makeCStaticLib("sdl2");
    sdl2.root_module.addIncludePath(b.path("vendor/sdl2-src/include"));
    sdl2.root_module.addIncludePath(b.path("vendor/sdl2-src/src"));
    sdl2.root_module.addIncludePath(b.path("vendor/sdl2-src/src/video/khronos"));

    const sdl_flags: []const []const u8 = &.{
        "-std=gnu11",
        "-DHAVE_LIBC=1",
        "-D_INC_WINSDKVER",
        "-DHAVE_SHELLSCALINGAPI_H=1",
        "-DSDL_VIDEO_RENDER_D3D=0",
        "-DSDL_VIDEO_RENDER_D3D11=0",
        "-DSDL_VIDEO_RENDER_D3D12=0",
        "-Wno-everything",
    };

    const sdl_common_dirs: []const []const u8 = &.{
        "vendor/sdl2-src/src",
        "vendor/sdl2-src/src/atomic",
        "vendor/sdl2-src/src/audio",
        "vendor/sdl2-src/src/audio/disk",
        "vendor/sdl2-src/src/audio/dummy",
        "vendor/sdl2-src/src/cpuinfo",
        "vendor/sdl2-src/src/dynapi",
        "vendor/sdl2-src/src/events",
        "vendor/sdl2-src/src/file",
        "vendor/sdl2-src/src/joystick",
        "vendor/sdl2-src/src/joystick/hidapi",
        "vendor/sdl2-src/src/joystick/hidapi/steam",
        "vendor/sdl2-src/src/joystick/virtual",
        "vendor/sdl2-src/src/haptic",
        "vendor/sdl2-src/src/hidapi",
        "vendor/sdl2-src/src/libm",
        "vendor/sdl2-src/src/locale",
        "vendor/sdl2-src/src/misc",
        "vendor/sdl2-src/src/power",
        "vendor/sdl2-src/src/render",
        "vendor/sdl2-src/src/render/opengl",
        "vendor/sdl2-src/src/render/opengles2",
        "vendor/sdl2-src/src/render/software",
        "vendor/sdl2-src/src/sensor",
        "vendor/sdl2-src/src/sensor/dummy",
        "vendor/sdl2-src/src/stdlib",
        "vendor/sdl2-src/src/thread",
        "vendor/sdl2-src/src/timer",
        "vendor/sdl2-src/src/video",
        "vendor/sdl2-src/src/video/dummy",
        "vendor/sdl2-src/src/video/yuv2rgb",
    };
    for (sdl_common_dirs) |dir_path| {
        const files = collectFiles(b, dir_path, &.{".c"}, false);
        if (files.len > 0) {
            sdl2.root_module.addCSourceFiles(.{
                .root = b.path(dir_path),
                .files = files,
                .flags = sdl_flags,
            });
        }
    }

    if (is_windows) {
        const sdl_win_dirs: []const []const u8 = &.{
            "vendor/sdl2-src/src/core/windows",
            "vendor/sdl2-src/src/misc/windows",
            "vendor/sdl2-src/src/audio/winmm",
            "vendor/sdl2-src/src/audio/directsound",
            "vendor/sdl2-src/src/audio/wasapi",
            "vendor/sdl2-src/src/video/windows",
            "vendor/sdl2-src/src/thread/windows",
            "vendor/sdl2-src/src/sensor/windows",
            "vendor/sdl2-src/src/power/windows",
            "vendor/sdl2-src/src/locale/windows",
            "vendor/sdl2-src/src/filesystem/windows",
            "vendor/sdl2-src/src/timer/windows",
            "vendor/sdl2-src/src/loadso/windows",
            "vendor/sdl2-src/src/joystick/windows",
            "vendor/sdl2-src/src/haptic/windows",
            "vendor/sdl2-src/src/render/direct3d",
            "vendor/sdl2-src/src/render/direct3d11",
            "vendor/sdl2-src/src/render/direct3d12",
        };
        for (sdl_win_dirs) |dir_path| {
            const files = collectFiles(b, dir_path, &.{".c"}, false);
            if (files.len > 0) {
                sdl2.root_module.addCSourceFiles(.{
                    .root = b.path(dir_path),
                    .files = files,
                    .flags = sdl_flags,
                });
            }
        }
        sdl2.root_module.addCSourceFile(.{
            .file = b.path("vendor/sdl2-src/src/thread/generic/SDL_syscond.c"),
            .flags = sdl_flags,
        });
    }

    const glew = native_ctx.makeCStaticLib("glew");
    glew.root_module.addIncludePath(b.path("vendor/glew-src/include"));
    glew.root_module.addCSourceFile(.{
        .file = b.path("vendor/glew-src/src/glew.c"),
        .flags = &.{ "-DGLEW_STATIC", "-Wno-everything" },
    });

    const native_libs = buildCommonLibs(native_ctx);

    const exe_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    const exe = b.addExecutable(.{
        .name = "kineti-pong",
        .root_module = exe_mod,
    });

    addKinetiEngineIncludes(exe_mod, b, false);
    if (is_windows) {
        exe_mod.addIncludePath(b.path("vendor/ffmpeg-src/include"));
    }

    const engine_sources: []const []const u8 = &.{
        "main.cpp",
        "game.cpp",
        "audio.cpp",
        "db.cpp",
        "net.cpp",
        "video.cpp",
        "ui.cpp",
        "physics_wrapper.cpp",
        "shader.cpp",
        "particles.cpp",
    };

    exe_mod.addCSourceFiles(.{
        .root = b.path("src/pong"),
        .files = engine_sources,
        .flags = &.{
            "-std=c++17",
            "-DSDL_MAIN_HANDLED",
            "-DGLEW_STATIC",
            "-Dflecs_STATIC",
            "-DFLECS_NO_CPP",
            "-DNOMINMAX",
            "-Wall",
            "-Wextra",
            "-Wno-unused-parameter",
            "-Wno-missing-field-initializers",
        },
    });

    exe_mod.linkLibrary(sdl2);
    exe_mod.linkLibrary(glew);
    exe_mod.linkLibrary(native_libs.flecs);
    exe_mod.linkLibrary(native_libs.sqlite3);
    exe_mod.linkLibrary(native_libs.box2d);
    exe_mod.linkLibrary(native_libs.bullet);
    exe_mod.linkLibrary(native_libs.soloud);
    exe_mod.linkLibrary(native_libs.imgui);

    if (is_windows) {
        for ([_][]const u8{
            "vendor/ffmpeg-src/lib/libavcodec.dll.a",
            "vendor/ffmpeg-src/lib/libavformat.dll.a",
            "vendor/ffmpeg-src/lib/libavutil.dll.a",
            "vendor/ffmpeg-src/lib/libswscale.dll.a",
        }) |imp_lib| {
            exe_mod.addObjectFile(b.path(imp_lib));
        }

        for ([_][]const u8{
            "opengl32",
            "ws2_32",
            "winmm",
            "gdi32",
            "user32",
            "kernel32",
            "ole32",
            "oleaut32",
            "imm32",
            "version",
            "setupapi",
            "uuid",
            "advapi32",
            "shell32",
            "dinput8",
            "cfgmgr32",
            "dxguid",
        }) |sys_lib| {
            exe_mod.linkSystemLibrary(sys_lib, .{});
        }
    } else {
        for ([_][]const u8{ "GL", "dl", "pthread", "avcodec", "avformat", "avutil", "swscale" }) |sys_lib| {
            exe_mod.linkSystemLibrary(sys_lib, .{});
        }
    }

    const install_exe = b.addInstallArtifact(exe, .{});
    b.getInstallStep().dependOn(&install_exe.step);

    if (is_windows) {
        for ([_][]const u8{
            "avcodec-62.dll",
            "avformat-62.dll",
            "avutil-60.dll",
            "swresample-6.dll",
            "swscale-9.dll",
        }) |dll_name| {
            const src_path = b.fmt("vendor/ffmpeg-src/bin/{s}", .{dll_name});
            const install_dll = b.addInstallBinFile(b.path(src_path), dll_name);
            b.getInstallStep().dependOn(&install_dll.step);
        }
    }

    const install_assets = b.addInstallDirectory(.{
        .source_dir = b.path("assets/pong"),
        .install_dir = .bin,
        .install_subdir = "assets/pong",
    });
    b.getInstallStep().dependOn(&install_assets.step);

    // --- `zig build run` ---
    const run_cmd = b.addSystemCommand(&.{b.fmt("{s}/bin/kineti-pong{s}", .{
        b.install_prefix,
        if (is_windows) ".exe" else "",
    })});
    run_cmd.setCwd(b.path("zig-out/bin"));
    run_cmd.step.dependOn(b.getInstallStep());
    const run_step = b.step("run-pong", "Run the Pong example (3D Table Tennis)");
    run_step.dependOn(&run_cmd.step);
    b.step("run", "Alias for run-pong").dependOn(&run_cmd.step);

    // --- `zig build demo` ---
    const demo_cmd = b.addSystemCommand(&.{
        b.fmt("{s}/bin/kineti-pong{s}", .{ b.install_prefix, if (is_windows) ".exe" else "" }),
        "--demo-record",
        "14",
        "raw_demo.mp4",
    });
    demo_cmd.setCwd(b.path("zig-out/bin"));
    demo_cmd.step.dependOn(b.getInstallStep());
    const demo_step = b.step("demo-pong", "Record 14s synchronized H.264 + AAC AI-vs-AI gameplay video");
    demo_step.dependOn(&demo_cmd.step);
    b.step("demo", "Alias for demo-pong").dependOn(&demo_cmd.step);

    // =========================================================================
    // 1b. Quake example (native): rig-driven, model-swappable skeletal sandbox
    // =========================================================================
    const jolt = buildJolt(native_ctx);
    const ozz_runtime = buildOzzRuntime(native_ctx);
    const ozz_offline = buildOzzOffline(native_ctx);
    const assimp = buildAssimp(native_ctx);

    const quake_flags = concatFlags(b, &.{
        &.{
            "-std=c++17",
            "-DSDL_MAIN_HANDLED",
            "-DGLEW_STATIC",
            "-Dflecs_STATIC",
            "-DJSON_NOEXCEPTION",
            "-DNOMINMAX",
            "-Wall",
            "-Wextra",
            "-Wno-unused-parameter",
            "-Wno-missing-field-initializers",
        },
        joltDefines(native_ctx),
        ozzDefines(native_ctx),
    });

    const quake_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    addQuakeIncludes(quake_mod, b, false);
    quake_mod.addIncludePath(b.path("include/pong"));
    if (is_windows) {
        quake_mod.addIncludePath(b.path("vendor/ffmpeg-src/include"));
    }
    quake_mod.addCSourceFiles(.{
        .root = b.path("src/quake"),
        .files = collectFiles(b, "src/quake", &.{".cpp"}, true),
        .flags = quake_flags,
    });
    quake_mod.addCSourceFile(.{
        .file = b.path("src/pong/video.cpp"),
        .flags = quake_flags,
    });
    quake_mod.linkLibrary(sdl2);
    quake_mod.linkLibrary(glew);
    quake_mod.linkLibrary(jolt);
    quake_mod.linkLibrary(ozz_runtime);
    quake_mod.linkLibrary(native_libs.soloud);
    quake_mod.linkLibrary(native_libs.imgui);
    if (is_windows) {
        for ([_][]const u8{
            "vendor/ffmpeg-src/lib/libavcodec.dll.a",
            "vendor/ffmpeg-src/lib/libavformat.dll.a",
            "vendor/ffmpeg-src/lib/libavutil.dll.a",
            "vendor/ffmpeg-src/lib/libswscale.dll.a",
        }) |imp_lib| {
            quake_mod.addObjectFile(b.path(imp_lib));
        }
    } else {
        for ([_][]const u8{ "avcodec", "avformat", "avutil", "swscale" }) |sys_lib| {
            quake_mod.linkSystemLibrary(sys_lib, .{});
        }
    }
    linkNativeSystemLibs(quake_mod, is_windows);

    const quake_exe = b.addExecutable(.{ .name = "kineti-quake", .root_module = quake_mod });
    const install_quake = b.addInstallArtifact(quake_exe, .{});
    b.getInstallStep().dependOn(&install_quake.step);

    const install_quake_assets = b.addInstallDirectory(.{
        .source_dir = b.path("assets/quake"),
        .install_dir = .bin,
        .install_subdir = "assets/quake",
    });
    b.getInstallStep().dependOn(&install_quake_assets.step);

    const run_quake_cmd = b.addSystemCommand(&.{b.fmt("{s}/bin/kineti-quake{s}", .{
        b.install_prefix,
        if (is_windows) ".exe" else "",
    })});
    run_quake_cmd.setCwd(b.path("zig-out/bin"));
    if (b.args) |args| run_quake_cmd.addArgs(args);
    run_quake_cmd.step.dependOn(b.getInstallStep());
    b.step("run-quake", "Run the Quake example (rig-driven skeletal sandbox)").dependOn(&run_quake_cmd.step);

    // Headless self-tests (no window): physics, rig, ragdoll, AI, weapons...
    const test_quake_cmd = b.addSystemCommand(&.{
        b.fmt("{s}/bin/kineti-quake{s}", .{ b.install_prefix, if (is_windows) ".exe" else "" }),
        "--selftest",
    });
    test_quake_cmd.setCwd(b.path("zig-out/bin"));
    test_quake_cmd.step.dependOn(b.getInstallStep());
    b.step("test-quake", "Run Quake headless self-tests").dependOn(&test_quake_cmd.step);

    // Record synchronized H.264 + AAC Quake gameplay video
    const demo_quake_cmd = b.addSystemCommand(&.{
        b.fmt("{s}/bin/kineti-quake{s}", .{ b.install_prefix, if (is_windows) ".exe" else "" }),
        "--demo-record",
        "12",
        "raw_quake_demo.mp4",
    });
    demo_quake_cmd.setCwd(b.path("zig-out/bin"));
    demo_quake_cmd.step.dependOn(b.getInstallStep());
    b.step("demo-quake", "Record 12s synchronized H.264 + AAC Quake skeletal sandbox video").dependOn(&demo_quake_cmd.step);

    // kineti-import: glTF 2.0 (Assimp) -> ozz skeleton/animations + .kskin (native tool)
    const import_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    for ([_][]const u8{
        "vendor-config/assimp",
        "vendor-config/zlib",
        "vendor/assimp-src/include",
        "vendor/ozz_animation-src/include",
        "vendor/nlohmann_json-src/include",
        "src/quake/asset",
    }) |inc| import_mod.addIncludePath(b.path(inc));
    import_mod.addCSourceFiles(.{
        .root = b.path("tools/import"),
        .files = collectFiles(b, "tools/import", &.{".cpp"}, false),
        .flags = concatFlags(b, &.{ &.{ "-std=c++17", "-Wall", "-Wextra", "-Wno-unused-parameter" }, ozzDefines(native_ctx) }),
    });
    import_mod.linkLibrary(assimp);
    import_mod.linkLibrary(ozz_offline);
    import_mod.linkLibrary(ozz_runtime);
    const import_exe = b.addExecutable(.{ .name = "kineti-import", .root_module = import_mod });
    const install_import = b.addInstallArtifact(import_exe, .{});
    b.getInstallStep().dependOn(&install_import.step);
    // =========================================================================
    // 2. WebAssembly Target (`zig build wasm` — 100% Zig compilation + em++ link)
    // =========================================================================
    const wasm_target = b.resolveTargetQuery(.{
        .cpu_arch = .wasm32,
        .os_tag = .emscripten,
    });
    const wasm_ctx = LibCtx{
        .b = b,
        .target = wasm_target,
        .optimize = if (optimize == .Debug) .ReleaseFast else optimize,
        .is_wasm = true,
        .emsdk_root = emsdk_root,
    };

    const wasm_libs = buildCommonLibs(wasm_ctx);

    const wasm_cpp_flags: []const []const u8 = &.{
        "-std=c++17",
        "-fno-exceptions",
        "-DSPDLOG_NO_EXCEPTIONS",
        "-DFMT_EXCEPTIONS=0",
        "-Dflecs_STATIC",
        "-DFLECS_NO_CPP",
        "-DFLECS_CUSTOM_BUILD",
        "-DFLECS_SYSTEM",
        "-DFLECS_PIPELINE",
        "-DFLECS_MODULE",
        "-DFLECS_OS_API_IMPL",
        "-DIMGUI_IMPL_OPENGL_ES3",
        "-Wall",
        "-Wextra",
        "-Wno-unused-parameter",
        "-Wno-missing-field-initializers",
        "-Wno-macro-redefined",
        "-Wno-bitwise-op-parentheses",
        "-Wno-shift-op-parentheses",
    };

    const kineti_main_obj_mod = b.createModule(.{
        .target = wasm_target,
        .optimize = wasm_ctx.optimize,
        .link_libc = false,
        .link_libcpp = false,
    });
    wasm_ctx.configureModule(kineti_main_obj_mod, true);
    addKinetiEngineIncludes(kineti_main_obj_mod, b, true);
    kineti_main_obj_mod.addCSourceFile(.{
        .file = b.path("src/pong/main.cpp"),
        .flags = wasm_cpp_flags,
    });
    const kineti_main_obj = b.addObject(.{
        .name = "kineti_main_wasm",
        .root_module = kineti_main_obj_mod,
    });

    const kineti_core_wasm = wasm_ctx.makeCppStaticLib("kineti_core_wasm");
    addKinetiEngineIncludes(kineti_core_wasm.root_module, b, true);
    kineti_core_wasm.root_module.addCSourceFiles(.{
        .root = b.path("src/pong"),
        .files = &.{
            "game.cpp",
            "audio.cpp",
            "db.cpp",
            "net.cpp",
            "video.cpp",
            "ui.cpp",
            "physics_wrapper.cpp",
            "shader.cpp",
            "particles.cpp",
        },
        .flags = wasm_cpp_flags,
    });

    const empp_exe = b.fmt(
        "{s}/upstream/emscripten/em++{s}",
        .{ emsdk_root, if (@import("builtin").os.tag == .windows) ".exe" else "" },
    );
    const em_link = b.addSystemCommand(&.{empp_exe});
    em_link.addArtifactArg(kineti_main_obj);
    em_link.addArtifactArg(kineti_core_wasm);
    em_link.addArtifactArg(wasm_libs.flecs);
    em_link.addArtifactArg(wasm_libs.sqlite3);
    em_link.addArtifactArg(wasm_libs.box2d);
    em_link.addArtifactArg(wasm_libs.bullet);
    em_link.addArtifactArg(wasm_libs.soloud);
    em_link.addArtifactArg(wasm_libs.imgui);
    em_link.addArgs(&.{
        "-O2",
        "-sUSE_SDL=2",
        "-sMAX_WEBGL_VERSION=2",
        "-sFULL_ES3=1",
        "-sALLOW_MEMORY_GROWTH=1",
        "-sASSERTIONS=0",
        "--shell-file",
    });
    em_link.addFileArg(b.path("web/pong/shell.html"));
    em_link.addArgs(&.{ "-o", "web/pong/index.html" });

    const wasm_pong_step = b.step("wasm-pong", "Build the Pong WebAssembly bundle in web/pong/");
    wasm_pong_step.dependOn(&em_link.step);

    // --- 2b. Quake WebAssembly bundle (`zig build wasm-quake`) ---
    const wasm_jolt = buildJolt(wasm_ctx);
    const wasm_ozz_runtime = buildOzzRuntime(wasm_ctx);
    const quake_wasm_flags = concatFlags(b, &.{
        &.{
            "-std=c++17",
            "-fno-exceptions",
            "-include",
            "vendor-config/jolt_wasm_prefix.h",
            "-DSPDLOG_NO_EXCEPTIONS",
            "-DFMT_EXCEPTIONS=0",
            "-DJSON_NOEXCEPTION",
            "-DIMGUI_IMPL_OPENGL_ES3",
            "-Wall",
            "-Wextra",
            "-Wno-unused-parameter",
            "-Wno-missing-field-initializers",
            "-Wno-macro-redefined",
            "-Wno-bitwise-op-parentheses",
            "-Wno-shift-op-parentheses",
        },
        joltDefines(wasm_ctx),
        ozzDefines(wasm_ctx),
    });

    const quake_main_obj_mod = b.createModule(.{
        .target = wasm_target,
        .optimize = wasm_ctx.optimize,
        .link_libc = false,
        .link_libcpp = false,
    });
    wasm_ctx.configureModule(quake_main_obj_mod, true);
    addQuakeIncludes(quake_main_obj_mod, b, true);
    quake_main_obj_mod.addCSourceFile(.{
        .file = b.path("src/quake/main.cpp"),
        .flags = quake_wasm_flags,
    });
    const quake_main_obj = b.addObject(.{
        .name = "kineti_quake_main_wasm",
        .root_module = quake_main_obj_mod,
    });

    const quake_core_wasm = wasm_ctx.makeCppStaticLib("kineti_quake_core_wasm");
    addQuakeIncludes(quake_core_wasm.root_module, b, true);
    quake_core_wasm.root_module.addCSourceFiles(.{
        .root = b.path("src/quake"),
        .files = &.{
            "physics/physics_world.cpp",
            "physics/character_controller.cpp",
            "rig/rig.cpp",
            "render/debug_renderer.cpp",
            "render/skin_renderer.cpp",
            "audio/audio.cpp",
            "game/game.cpp",
        },
        .flags = quake_wasm_flags,
    });

    const em_quake_link = b.addSystemCommand(&.{empp_exe});
    em_quake_link.addArtifactArg(quake_main_obj);
    em_quake_link.addArtifactArg(quake_core_wasm);
    em_quake_link.addArtifactArg(wasm_jolt);
    em_quake_link.addArtifactArg(wasm_ozz_runtime);
    em_quake_link.addArtifactArg(wasm_libs.soloud);
    em_quake_link.addArtifactArg(wasm_libs.imgui);
    em_quake_link.addArgs(&.{
        "-O2",
        "-sUSE_SDL=2",
        "-sMAX_WEBGL_VERSION=2",
        "-sFULL_ES3=1",
        "-sALLOW_MEMORY_GROWTH=1",
        "-sASSERTIONS=0",
        "--preload-file",
        "assets/quake/baked@/assets/quake/baked",
        "--preload-file",
        "assets/quake/levels@/assets/quake/levels",
        "--shell-file",
    });
    em_quake_link.addFileArg(b.path("web/quake/shell.html"));
    em_quake_link.addArgs(&.{ "-o", "web/quake/index.html" });

    const wasm_quake_step = b.step("wasm-quake", "Build the Quake WebAssembly bundle in web/quake/");
    wasm_quake_step.dependOn(&em_quake_link.step);

    const wasm_step = b.step("wasm", "Build all WebAssembly bundles in web/");
    wasm_step.dependOn(&em_link.step);
    wasm_step.dependOn(&em_quake_link.step);
}
