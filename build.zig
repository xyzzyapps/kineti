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
    headless: bool = false,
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
    imgui: ?*std.Build.Step.Compile,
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
    var imgui: ?*std.Build.Step.Compile = null;
    if (!ctx.headless) {
        const ig = ctx.makeCppStaticLib("imgui");
        ig.root_module.addIncludePath(b.path("vendor/cimgui-src/imgui"));
        ig.root_module.addIncludePath(b.path("vendor/cimgui-src/imgui/backends"));
        if (!ctx.is_wasm) {
            if (ctx.target.result.os.tag == .windows) {
                ig.root_module.addIncludePath(b.path("vendor/sdl2-src/include"));
            } else {
                ig.root_module.linkSystemLibrary("SDL2", .{});
            }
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
        ig.root_module.addCSourceFiles(.{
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
        imgui = ig;
    }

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

fn addCoreIncludes(
    m: *std.Build.Module,
    b: *std.Build,
    is_wasm: bool,
    is_windows: bool,
    headless: bool,
    enable_ffmpeg: bool,
) void {
    m.addIncludePath(b.path("src/core"));
    m.addIncludePath(b.path("vendor/joltphysics-src"));
    m.addIncludePath(b.path("vendor/ozz_animation-src/include"));
    m.addIncludePath(b.path("vendor/nlohmann_json-src/include"));
    m.addIncludePath(b.path("vendor/glm-src"));
    m.addIncludePath(b.path("vendor/stb-src"));
    m.addIncludePath(b.path("vendor/spdlog-src/include"));
    m.addIncludePath(b.path("vendor/flecs-src/include"));
    m.addIncludePath(b.path("vendor/soloud-src/include"));
    if (!headless) {
        m.addIncludePath(b.path("vendor/cimgui-src/imgui"));
        m.addIncludePath(b.path("vendor/cimgui-src/imgui/backends"));
    }
    if (!is_wasm and !headless) {
        if (is_windows) {
            m.addIncludePath(b.path("vendor/sdl2-src/include"));
            if (enable_ffmpeg) {
                m.addIncludePath(b.path("vendor/ffmpeg-src/include"));
            }
        }
        m.addIncludePath(b.path("vendor/glew-src/include"));
    }
}

fn addDuelIncludes(
    m: *std.Build.Module,
    b: *std.Build,
    is_wasm: bool,
    is_windows: bool,
    headless: bool,
    enable_ffmpeg: bool,
) void {
    m.addIncludePath(b.path("src/core"));
    m.addIncludePath(b.path("src/duel"));
    m.addIncludePath(b.path("vendor/box2d-src/include"));
    m.addIncludePath(b.path("vendor/spdlog-src/include"));
    m.addIncludePath(b.path("vendor/soloud-src/include"));
    if (!headless) {
        m.addIncludePath(b.path("vendor/cimgui-src/imgui"));
        m.addIncludePath(b.path("vendor/cimgui-src/imgui/backends"));
    }
    if (!is_wasm and !headless) {
        if (is_windows) {
            m.addIncludePath(b.path("vendor/sdl2-src/include"));
            if (enable_ffmpeg) {
                m.addIncludePath(b.path("vendor/ffmpeg-src/include"));
            }
        }
        m.addIncludePath(b.path("vendor/glew-src/include"));
    }
}

fn buildKinetiCore(
    ctx: LibCtx,
    is_windows: bool,
    enable_ffmpeg: bool,
    flags: []const []const u8,
) *std.Build.Step.Compile {
    const b = ctx.b;
    const lib = ctx.makeCppStaticLib(if (ctx.is_wasm) "kineti_core_wasm_3d" else "kineti_core");
    addCoreIncludes(lib.root_module, b, ctx.is_wasm, is_windows, ctx.headless, enable_ffmpeg);

    var srcs: std.ArrayList([]const u8) = .empty;
    srcs.appendSlice(b.allocator, &.{
        "physics/physics_world.cpp",
        "physics/character_controller.cpp",
        "rig/rig.cpp",
        "render/skin_renderer.cpp",
        "audio/audio.cpp",
        "video/video.cpp",
    }) catch @panic("OOM");
    if (!ctx.headless) {
        srcs.append(b.allocator, "render/debug_renderer.cpp") catch @panic("OOM");
    }

    lib.root_module.addCSourceFiles(.{
        .root = b.path("src/core"),
        .files = srcs.toOwnedSlice(b.allocator) catch @panic("OOM"),
        .flags = flags,
    });
    if (!ctx.is_wasm and !ctx.headless and !is_windows) {
        lib.root_module.linkSystemLibrary("SDL2", .{});
    }
    return lib;
}

fn linkNativeSystemLibs(m: *std.Build.Module, b: *std.Build, is_windows: bool, headless: bool, enable_ffmpeg: bool) void {
    if (headless) {
        if (is_windows) {
            for ([_][]const u8{ "ws2_32", "winmm", "user32", "kernel32", "advapi32" }) |sys_lib| {
                m.linkSystemLibrary(sys_lib, .{});
            }
        } else {
            for ([_][]const u8{ "dl", "pthread" }) |sys_lib| {
                m.linkSystemLibrary(sys_lib, .{});
            }
        }
        return;
    }

    if (is_windows) {
        if (enable_ffmpeg) {
            for ([_][]const u8{
                "vendor/ffmpeg-src/lib/libavcodec.dll.a",
                "vendor/ffmpeg-src/lib/libavformat.dll.a",
                "vendor/ffmpeg-src/lib/libavutil.dll.a",
                "vendor/ffmpeg-src/lib/libswscale.dll.a",
            }) |imp_lib| m.addObjectFile(b.path(imp_lib));
        }
        for ([_][]const u8{
            "opengl32", "ws2_32", "winmm", "gdi32", "user32", "kernel32", "ole32",
            "oleaut32", "imm32", "version", "setupapi", "uuid", "advapi32", "shell32",
            "dinput8", "cfgmgr32", "dxguid",
        }) |sys_lib| m.linkSystemLibrary(sys_lib, .{});
    } else {
        m.linkSystemLibrary("SDL2", .{});
        for ([_][]const u8{ "GL", "dl", "pthread" }) |sys_lib| m.linkSystemLibrary(sys_lib, .{});
        if (enable_ffmpeg) {
            for ([_][]const u8{ "avcodec", "avformat", "avutil", "swscale" }) |sys_lib| {
                m.linkSystemLibrary(sys_lib, .{});
            }
        }
    }
}

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const is_windows = target.result.os.tag == .windows;
    const headless = b.option(
        bool,
        "headless",
        "Build headless CLI/self-test binaries without SDL2/OpenGL/ImGui (used for Linux cross-compile)",
    ) orelse false;
    const enable_ffmpeg = b.option(
        bool,
        "ffmpeg",
        "Enable FFmpeg MP4 video/audio recording (native desktop only)",
    ) orelse (!headless and target.query.isNative());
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
        .headless = headless,
        .emsdk_root = emsdk_root,
    };

    // Windows compiles SDL2 from vendored source; Linux links system libSDL2.
    var sdl2: ?*std.Build.Step.Compile = null;
    if (!headless and is_windows) {
        const sdl = native_ctx.makeCStaticLib("sdl2");
        sdl.root_module.addIncludePath(b.path("vendor/sdl2-src/include"));
        sdl.root_module.addIncludePath(b.path("vendor/sdl2-src/src"));
        sdl.root_module.addIncludePath(b.path("vendor/sdl2-src/src/video/khronos"));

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
                sdl.root_module.addCSourceFiles(.{
                    .root = b.path(dir_path),
                    .files = files,
                    .flags = sdl_flags,
                });
            }
        }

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
                sdl.root_module.addCSourceFiles(.{
                    .root = b.path(dir_path),
                    .files = files,
                    .flags = sdl_flags,
                });
            }
        }
        sdl.root_module.addCSourceFile(.{
            .file = b.path("vendor/sdl2-src/src/thread/generic/SDL_syscond.c"),
            .flags = sdl_flags,
        });
        sdl2 = sdl;
    }

    var glew: ?*std.Build.Step.Compile = null;
    if (!headless) {
        const g = native_ctx.makeCStaticLib("glew");
        g.root_module.addIncludePath(b.path("vendor/glew-src/include"));
        g.root_module.addCSourceFile(.{
            .file = b.path("vendor/glew-src/src/glew.c"),
            .flags = &.{ "-DGLEW_STATIC", "-Wno-everything" },
        });
        glew = g;
    }

    const native_libs = buildCommonLibs(native_ctx);

    if (!headless) {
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
        if (is_windows and enable_ffmpeg) {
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

        if (sdl2) |s| exe_mod.linkLibrary(s);
        if (glew) |g| exe_mod.linkLibrary(g);
        exe_mod.linkLibrary(native_libs.flecs);
        exe_mod.linkLibrary(native_libs.sqlite3);
        exe_mod.linkLibrary(native_libs.box2d);
        exe_mod.linkLibrary(native_libs.bullet);
        exe_mod.linkLibrary(native_libs.soloud);
        if (native_libs.imgui) |ig| exe_mod.linkLibrary(ig);
        linkNativeSystemLibs(exe_mod, b, is_windows, false, enable_ffmpeg);

        const install_exe = b.addInstallArtifact(exe, .{});
        b.getInstallStep().dependOn(&install_exe.step);

        if (is_windows and enable_ffmpeg) {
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

        const run_cmd = b.addSystemCommand(&.{b.fmt("{s}/bin/kineti-pong{s}", .{
            b.install_prefix,
            if (is_windows) ".exe" else "",
        })});
        run_cmd.setCwd(b.path("zig-out/bin"));
        run_cmd.step.dependOn(b.getInstallStep());
        const run_step = b.step("run-pong", "Run the Pong example (3D Table Tennis)");
        run_step.dependOn(&run_cmd.step);
        b.step("run", "Alias for run-pong").dependOn(&run_cmd.step);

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
    }

    // =========================================================================
    // 1b. Shared Core (`src/core/`) + Quake, Hades, and Cowboy Duel Examples
    // =========================================================================
    const jolt = buildJolt(native_ctx);
    const ozz_runtime = buildOzzRuntime(native_ctx);
    const ozz_offline = buildOzzOffline(native_ctx);
    const assimp = buildAssimp(native_ctx);

    var core_flag_list: std.ArrayList([]const u8) = .empty;
    core_flag_list.appendSlice(b.allocator, &.{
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
    }) catch @panic("OOM");
    if (headless) {
        core_flag_list.append(b.allocator, "-DKINETI_HEADLESS") catch @panic("OOM");
    } else if (enable_ffmpeg) {
        core_flag_list.append(b.allocator, "-DKINETI_ENABLE_FFMPEG") catch @panic("OOM");
    }
    core_flag_list.appendSlice(b.allocator, joltDefines(native_ctx)) catch @panic("OOM");
    core_flag_list.appendSlice(b.allocator, ozzDefines(native_ctx)) catch @panic("OOM");
    const core_flags = core_flag_list.toOwnedSlice(b.allocator) catch @panic("OOM");

    const kineti_core = buildKinetiCore(native_ctx, is_windows, enable_ffmpeg, core_flags);

    const test_step = b.step("test", "Run all headless self-tests (Quake + Hades + Cowboy Duel)");

    // Helper block for Quake and Hades (both built strictly on `kineti_core`)
    const CoreExampleSpec = struct {
        exe_name: []const u8,
        src_dir: []const u8,
        files: []const []const u8,
        run_name: []const u8,
        run_desc: []const u8,
        test_name: []const u8,
        test_desc: []const u8,
        demo_name: []const u8,
        demo_out: []const u8,
    };
    const core_examples = [_]CoreExampleSpec{
        .{
            .exe_name = "kineti-quake",
            .src_dir = "src/quake",
            .files = &.{ "game/game.cpp", "main.cpp" },
            .run_name = "run-quake",
            .run_desc = "Run the Quake example (rig-driven skeletal sandbox)",
            .test_name = "test-quake",
            .test_desc = "Run Quake headless self-tests",
            .demo_name = "demo-quake",
            .demo_out = "raw_quake_demo.mp4",
        },
        .{
            .exe_name = "kineti-hades",
            .src_dir = "src/hades",
            .files = &.{ "game.cpp", "main.cpp" },
            .run_name = "run-hades",
            .run_desc = "Run the Hades isometric training example",
            .test_name = "test-hades",
            .test_desc = "Run Hades isometric headless self-tests",
            .demo_name = "demo-hades",
            .demo_out = "raw_hades_demo.mp4",
        },
    };

    for (core_examples) |spec| {
        const app_mod = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
            .link_libcpp = true,
        });
        addCoreIncludes(app_mod, b, false, is_windows, headless, enable_ffmpeg);
        app_mod.addIncludePath(b.path(spec.src_dir));
        app_mod.addCSourceFiles(.{
            .root = b.path(spec.src_dir),
            .files = spec.files,
            .flags = core_flags,
        });
        if (sdl2) |s| app_mod.linkLibrary(s);
        if (glew) |g| app_mod.linkLibrary(g);
        app_mod.linkLibrary(kineti_core);
        app_mod.linkLibrary(jolt);
        app_mod.linkLibrary(ozz_runtime);
        app_mod.linkLibrary(native_libs.soloud);
        if (native_libs.imgui) |ig| app_mod.linkLibrary(ig);
        linkNativeSystemLibs(app_mod, b, is_windows, headless, enable_ffmpeg);

        const app_exe = b.addExecutable(.{ .name = spec.exe_name, .root_module = app_mod });
        const install_app = b.addInstallArtifact(app_exe, .{});
        b.getInstallStep().dependOn(&install_app.step);

        const bin_path = b.fmt("{s}/bin/{s}{s}", .{
            b.install_prefix,
            spec.exe_name,
            if (is_windows) ".exe" else "",
        });
        const run_app = b.addSystemCommand(&.{bin_path});
        run_app.setCwd(b.path("zig-out/bin"));
        if (b.args) |args| run_app.addArgs(args);
        run_app.step.dependOn(b.getInstallStep());
        b.step(spec.run_name, spec.run_desc).dependOn(&run_app.step);

        const test_app = b.addSystemCommand(&.{ bin_path, "--selftest" });
        test_app.setCwd(b.path("zig-out/bin"));
        test_app.step.dependOn(b.getInstallStep());
        const tstep = b.step(spec.test_name, spec.test_desc);
        tstep.dependOn(&test_app.step);
        test_step.dependOn(&test_app.step);

        const demo_app = b.addSystemCommand(&.{ bin_path, "--demo-record", "12", spec.demo_out });
        demo_app.setCwd(b.path("zig-out/bin"));
        demo_app.step.dependOn(b.getInstallStep());
        b.step(spec.demo_name, "Record 12s synchronized H.264 + AAC demo video").dependOn(&demo_app.step);
    }

    // Install shared Quake/Hades skeletal & level assets once
    const install_quake_assets = b.addInstallDirectory(.{
        .source_dir = b.path("assets/quake"),
        .install_dir = .bin,
        .install_subdir = "assets/quake",
    });
    b.getInstallStep().dependOn(&install_quake_assets.step);

    // --- 1c. Cowboy Duel 2D example (Box2D 3.0 + decoupled 2D skins + shared audio/video) ---
    {
        const duel_mod = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
            .link_libcpp = true,
        });
        addDuelIncludes(duel_mod, b, false, is_windows, headless, enable_ffmpeg);

        var duel_srcs: std.ArrayList([]const u8) = .empty;
        duel_srcs.appendSlice(b.allocator, &.{ "rig2d.cpp", "game.cpp", "main.cpp" }) catch @panic("OOM");
        if (!headless) {
            duel_srcs.append(b.allocator, "skin2d.cpp") catch @panic("OOM");
        }
        duel_mod.addCSourceFiles(.{
            .root = b.path("src/duel"),
            .files = duel_srcs.toOwnedSlice(b.allocator) catch @panic("OOM"),
            .flags = core_flags,
        });
        duel_mod.addCSourceFiles(.{
            .root = b.path("src/core"),
            .files = &.{ "audio/audio.cpp", "video/video.cpp" },
            .flags = core_flags,
        });
        if (sdl2) |s| duel_mod.linkLibrary(s);
        if (glew) |g| duel_mod.linkLibrary(g);
        duel_mod.linkLibrary(native_libs.box2d);
        duel_mod.linkLibrary(native_libs.soloud);
        if (native_libs.imgui) |ig| duel_mod.linkLibrary(ig);
        linkNativeSystemLibs(duel_mod, b, is_windows, headless, enable_ffmpeg);

        const duel_exe = b.addExecutable(.{ .name = "kineti-duel", .root_module = duel_mod });
        const install_duel = b.addInstallArtifact(duel_exe, .{});
        b.getInstallStep().dependOn(&install_duel.step);

        const duel_bin = b.fmt("{s}/bin/kineti-duel{s}", .{
            b.install_prefix,
            if (is_windows) ".exe" else "",
        });
        const run_duel = b.addSystemCommand(&.{duel_bin});
        run_duel.setCwd(b.path("zig-out/bin"));
        if (b.args) |args| run_duel.addArgs(args);
        run_duel.step.dependOn(b.getInstallStep());
        b.step("run-duel", "Run the Cowboy Duel 2D example (Box2D 3.0)").dependOn(&run_duel.step);

        const test_duel = b.addSystemCommand(&.{ duel_bin, "--selftest" });
        test_duel.setCwd(b.path("zig-out/bin"));
        test_duel.step.dependOn(b.getInstallStep());
        b.step("test-duel", "Run Cowboy Duel headless self-tests").dependOn(&test_duel.step);
        test_step.dependOn(&test_duel.step);

        const demo_duel = b.addSystemCommand(&.{ duel_bin, "--demo-record", "10", "raw_duel_demo.mp4" });
        demo_duel.setCwd(b.path("zig-out/bin"));
        demo_duel.step.dependOn(b.getInstallStep());
        b.step("demo-duel", "Record 10s synchronized H.264 + AAC Cowboy Duel video").dependOn(&demo_duel.step);
    }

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
        "src/core/asset",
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
    em_link.addArtifactArg(wasm_libs.imgui.?);
    em_link.addArgs(&.{
        "-O2",
        "-sUSE_SDL=2",
        "-sMAX_WEBGL_VERSION=2",
        "-sFULL_ES3=1",
        "-sALLOW_MEMORY_GROWTH=1",
        "-sSTACK_SIZE=1048576",
        "-sASSERTIONS=0",
        "--shell-file",
    });
    em_link.addFileArg(b.path("web/pong/shell.html"));
    em_link.addArgs(&.{ "-o", "web/pong/index.html" });

    const wasm_pong_step = b.step("wasm-pong", "Build the Pong WebAssembly bundle in web/pong/");
    wasm_pong_step.dependOn(&em_link.step);

    // --- 2b. Shared Core (`kineti_core_wasm_3d`) + Quake + Hades + Cowboy Duel WASM ---
    const wasm_jolt = buildJolt(wasm_ctx);
    const wasm_ozz_runtime = buildOzzRuntime(wasm_ctx);
    const core_wasm_flags = concatFlags(b, &.{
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

    const kineti_core_wasm_3d = buildKinetiCore(wasm_ctx, false, false, core_wasm_flags);

    // Quake WASM (`zig build wasm-quake`)
    const quake_main_obj_mod = b.createModule(.{
        .target = wasm_target,
        .optimize = wasm_ctx.optimize,
        .link_libc = false,
        .link_libcpp = false,
    });
    wasm_ctx.configureModule(quake_main_obj_mod, true);
    addCoreIncludes(quake_main_obj_mod, b, true, false, false, false);
    quake_main_obj_mod.addIncludePath(b.path("src/quake"));
    quake_main_obj_mod.addCSourceFile(.{
        .file = b.path("src/quake/main.cpp"),
        .flags = core_wasm_flags,
    });
    const quake_main_obj = b.addObject(.{
        .name = "kineti_quake_main_wasm",
        .root_module = quake_main_obj_mod,
    });

    const quake_game_wasm = wasm_ctx.makeCppStaticLib("kineti_quake_game_wasm");
    addCoreIncludes(quake_game_wasm.root_module, b, true, false, false, false);
    quake_game_wasm.root_module.addIncludePath(b.path("src/quake"));
    quake_game_wasm.root_module.addCSourceFile(.{
        .file = b.path("src/quake/game/game.cpp"),
        .flags = core_wasm_flags,
    });

    const em_quake_link = b.addSystemCommand(&.{empp_exe});
    em_quake_link.addArtifactArg(quake_main_obj);
    em_quake_link.addArtifactArg(quake_game_wasm);
    em_quake_link.addArtifactArg(kineti_core_wasm_3d);
    em_quake_link.addArtifactArg(wasm_jolt);
    em_quake_link.addArtifactArg(wasm_ozz_runtime);
    em_quake_link.addArtifactArg(wasm_libs.soloud);
    em_quake_link.addArtifactArg(wasm_libs.imgui.?);
    em_quake_link.addArgs(&.{
        "-O2",
        "-sUSE_SDL=2",
        "-sMAX_WEBGL_VERSION=2",
        "-sFULL_ES3=1",
        "-sALLOW_MEMORY_GROWTH=1",
        "-sSTACK_SIZE=1048576",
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

    // Hades WASM (`zig build wasm-hades`)
    const hades_main_obj_mod = b.createModule(.{
        .target = wasm_target,
        .optimize = wasm_ctx.optimize,
        .link_libc = false,
        .link_libcpp = false,
    });
    wasm_ctx.configureModule(hades_main_obj_mod, true);
    addCoreIncludes(hades_main_obj_mod, b, true, false, false, false);
    hades_main_obj_mod.addIncludePath(b.path("src/hades"));
    hades_main_obj_mod.addCSourceFile(.{
        .file = b.path("src/hades/main.cpp"),
        .flags = core_wasm_flags,
    });
    const hades_main_obj = b.addObject(.{
        .name = "kineti_hades_main_wasm",
        .root_module = hades_main_obj_mod,
    });

    const hades_game_wasm = wasm_ctx.makeCppStaticLib("kineti_hades_game_wasm");
    addCoreIncludes(hades_game_wasm.root_module, b, true, false, false, false);
    hades_game_wasm.root_module.addIncludePath(b.path("src/hades"));
    hades_game_wasm.root_module.addCSourceFile(.{
        .file = b.path("src/hades/game.cpp"),
        .flags = core_wasm_flags,
    });

    const em_hades_link = b.addSystemCommand(&.{empp_exe});
    em_hades_link.addArtifactArg(hades_main_obj);
    em_hades_link.addArtifactArg(hades_game_wasm);
    em_hades_link.addArtifactArg(kineti_core_wasm_3d);
    em_hades_link.addArtifactArg(wasm_jolt);
    em_hades_link.addArtifactArg(wasm_ozz_runtime);
    em_hades_link.addArtifactArg(wasm_libs.soloud);
    em_hades_link.addArtifactArg(wasm_libs.imgui.?);
    em_hades_link.addArgs(&.{
        "-O2",
        "-sUSE_SDL=2",
        "-sMAX_WEBGL_VERSION=2",
        "-sFULL_ES3=1",
        "-sALLOW_MEMORY_GROWTH=1",
        "-sSTACK_SIZE=1048576",
        "-sASSERTIONS=0",
        "--preload-file",
        "assets/quake/baked@/assets/quake/baked",
        "--shell-file",
    });
    em_hades_link.addFileArg(b.path("web/hades/shell.html"));
    em_hades_link.addArgs(&.{ "-o", "web/hades/index.html" });

    const wasm_hades_step = b.step("wasm-hades", "Build the Hades Isometric Training WebAssembly bundle in web/hades/");
    wasm_hades_step.dependOn(&em_hades_link.step);

    // Cowboy Duel 2D WASM (`zig build wasm-duel`)
    const duel_wasm_flags: []const []const u8 = &.{
        "-std=c++17",
        "-fno-exceptions",
        "-DSPDLOG_NO_EXCEPTIONS",
        "-DFMT_EXCEPTIONS=0",
        "-DIMGUI_IMPL_OPENGL_ES3",
        "-Wall",
        "-Wextra",
        "-Wno-unused-parameter",
        "-Wno-missing-field-initializers",
    };

    const duel_main_obj_mod = b.createModule(.{
        .target = wasm_target,
        .optimize = wasm_ctx.optimize,
        .link_libc = false,
        .link_libcpp = false,
    });
    wasm_ctx.configureModule(duel_main_obj_mod, true);
    addDuelIncludes(duel_main_obj_mod, b, true, false, false, false);
    duel_main_obj_mod.addCSourceFile(.{
        .file = b.path("src/duel/main.cpp"),
        .flags = duel_wasm_flags,
    });
    const duel_main_obj = b.addObject(.{
        .name = "kineti_duel_main_wasm",
        .root_module = duel_main_obj_mod,
    });

    const duel_game_wasm = wasm_ctx.makeCppStaticLib("kineti_duel_game_wasm");
    addDuelIncludes(duel_game_wasm.root_module, b, true, false, false, false);
    duel_game_wasm.root_module.addCSourceFiles(.{
        .root = b.path("src/duel"),
        .files = &.{ "rig2d.cpp", "game.cpp", "skin2d.cpp" },
        .flags = duel_wasm_flags,
    });
    duel_game_wasm.root_module.addCSourceFiles(.{
        .root = b.path("src/core"),
        .files = &.{ "audio/audio.cpp", "video/video.cpp" },
        .flags = duel_wasm_flags,
    });

    const em_duel_link = b.addSystemCommand(&.{empp_exe});
    em_duel_link.addArtifactArg(duel_main_obj);
    em_duel_link.addArtifactArg(duel_game_wasm);
    em_duel_link.addArtifactArg(wasm_libs.box2d);
    em_duel_link.addArtifactArg(wasm_libs.soloud);
    em_duel_link.addArtifactArg(wasm_libs.imgui.?);
    em_duel_link.addArgs(&.{
        "-O2",
        "-sUSE_SDL=2",
        "-sMAX_WEBGL_VERSION=2",
        "-sFULL_ES3=1",
        "-sALLOW_MEMORY_GROWTH=1",
        "-sSTACK_SIZE=1048576",
        "-sASSERTIONS=0",
        "--shell-file",
    });
    em_duel_link.addFileArg(b.path("web/duel/shell.html"));
    em_duel_link.addArgs(&.{ "-o", "web/duel/index.html" });

    const wasm_duel_step = b.step("wasm-duel", "Build the Cowboy Duel 2D WebAssembly bundle in web/duel/");
    wasm_duel_step.dependOn(&em_duel_link.step);

    const wasm_step = b.step("wasm", "Build all WebAssembly bundles in web/");
    wasm_step.dependOn(&em_link.step);
    wasm_step.dependOn(&em_quake_link.step);
    wasm_step.dependOn(&em_hades_link.step);
    wasm_step.dependOn(&em_duel_link.step);
}
