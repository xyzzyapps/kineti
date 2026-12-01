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

fn makeCppStaticLib(
    b: *std.Build,
    name: []const u8,
    target: std.Build.ResolvedTarget,
    optimize: std.builtin.OptimizeMode,
) *std.Build.Step.Compile {
    const mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    return b.addLibrary(.{
        .linkage = .static,
        .name = name,
        .root_module = mod,
    });
}

fn makeCStaticLib(
    b: *std.Build,
    name: []const u8,
    target: std.Build.ResolvedTarget,
    optimize: std.builtin.OptimizeMode,
) *std.Build.Step.Compile {
    const mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    return b.addLibrary(.{
        .linkage = .static,
        .name = name,
        .root_module = mod,
    });
}

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const is_windows = target.result.os.tag == .windows;

    // --- 1. SDL2 (static, compiled with Zig CC, zero MSVC) ---
    const sdl2 = makeCStaticLib(b, "sdl2", target, optimize);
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

    // --- 2. GLEW (static) ---
    const glew = makeCStaticLib(b, "glew", target, optimize);
    glew.root_module.addIncludePath(b.path("vendor/glew-src/include"));
    glew.root_module.addCSourceFile(.{
        .file = b.path("vendor/glew-src/src/glew.c"),
        .flags = &.{ "-DGLEW_STATIC", "-Wno-everything" },
    });

    // --- 3. Flecs (static amalgamation) ---
    const flecs = makeCStaticLib(b, "flecs", target, optimize);
    flecs.root_module.addIncludePath(b.path("vendor/flecs-src/include"));
    flecs.root_module.addCSourceFile(.{
        .file = b.path("vendor/flecs-src/flecs.c"),
        .flags = &.{ "-std=gnu11", "-Dflecs_STATIC", "-Wno-everything" },
    });

    // --- 4. SQLite3 ---
    const sqlite3 = makeCStaticLib(b, "sqlite3", target, optimize);
    sqlite3.root_module.addIncludePath(b.path("vendor/sqlite3-src"));
    sqlite3.root_module.addCSourceFile(.{
        .file = b.path("vendor/sqlite3-src/sqlite3.c"),
        .flags = &.{ "-std=gnu11", "-Wno-everything" },
    });

    // --- 5. Box2D 3.0 ---
    const box2d = makeCStaticLib(b, "box2d", target, optimize);
    box2d.root_module.addIncludePath(b.path("vendor/box2d-src/include"));
    box2d.root_module.addIncludePath(b.path("vendor/box2d-src/src"));
    box2d.root_module.addIncludePath(b.path("vendor/box2d-src/extern/simde"));
    box2d.root_module.addCSourceFiles(.{
        .root = b.path("vendor/box2d-src/src"),
        .files = collectFiles(b, "vendor/box2d-src/src", &.{".c"}, false),
        .flags = &.{ "-std=c17", "-Wno-everything" },
    });

    // --- 6. Bullet Physics 3.25 ---
    const bullet = makeCppStaticLib(b, "bullet", target, optimize);
    bullet.root_module.addIncludePath(b.path("vendor/bullet-src/src"));
    const bullet_flags: []const []const u8 = &.{ "-std=c++17", "-Wno-everything" };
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

    // --- 7. SoLoud (SDL2 static backend) ---
    const soloud = makeCppStaticLib(b, "soloud", target, optimize);
    soloud.root_module.addIncludePath(b.path("vendor/soloud-src/include"));
    soloud.root_module.addIncludePath(b.path("vendor/sdl2-src/include"));
    const soloud_cpp_flags: []const []const u8 = &.{ "-std=c++17", "-DWITH_SDL2_STATIC", "-Wno-everything" };
    const soloud_c_flags: []const []const u8 = &.{ "-std=gnu11", "-DWITH_SDL2_STATIC", "-Wno-everything" };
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
        .file = b.path("vendor/soloud-src/src/backend/sdl2_static/soloud_sdl2_static.cpp"),
        .flags = soloud_cpp_flags,
    });

    // --- 8. Dear ImGui (via cimgui/imgui) ---
    const imgui = makeCppStaticLib(b, "imgui", target, optimize);
    imgui.root_module.addIncludePath(b.path("vendor/cimgui-src/imgui"));
    imgui.root_module.addIncludePath(b.path("vendor/cimgui-src/imgui/backends"));
    imgui.root_module.addIncludePath(b.path("vendor/sdl2-src/include"));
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
        .flags = &.{ "-std=c++17", "-Wno-everything" },
    });

    // --- Main Executable: Kineti ---
    const exe_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    const exe = b.addExecutable(.{
        .name = "kineti",
        .root_module = exe_mod,
    });

    exe_mod.addIncludePath(b.path("include"));
    exe_mod.addIncludePath(b.path("src"));
    exe_mod.addIncludePath(b.path("vendor/glm-src"));
    exe_mod.addIncludePath(b.path("vendor/stb-src"));
    exe_mod.addIncludePath(b.path("vendor/spdlog-src/include"));
    exe_mod.addIncludePath(b.path("vendor/sdl2-src/include"));
    exe_mod.addIncludePath(b.path("vendor/glew-src/include"));
    exe_mod.addIncludePath(b.path("vendor/flecs-src/include"));
    exe_mod.addIncludePath(b.path("vendor/box2d-src/include"));
    exe_mod.addIncludePath(b.path("vendor/sqlite3-src"));
    exe_mod.addIncludePath(b.path("vendor/soloud-src/include"));
    exe_mod.addIncludePath(b.path("vendor/cimgui-src/imgui"));
    exe_mod.addIncludePath(b.path("vendor/cimgui-src/imgui/backends"));
    exe_mod.addIncludePath(b.path("vendor/bullet-src/src"));
    if (is_windows) {
        exe_mod.addIncludePath(b.path("vendor/ffmpeg-src/include"));
    }

    exe_mod.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{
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
        },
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
    exe_mod.linkLibrary(flecs);
    exe_mod.linkLibrary(sqlite3);
    exe_mod.linkLibrary(box2d);
    exe_mod.linkLibrary(bullet);
    exe_mod.linkLibrary(soloud);
    exe_mod.linkLibrary(imgui);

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
        .source_dir = b.path("assets"),
        .install_dir = .bin,
        .install_subdir = "assets",
    });
    b.getInstallStep().dependOn(&install_assets.step);

    // --- `zig build run` ---
    const run_cmd = b.addSystemCommand(&.{b.fmt("{s}/bin/kineti{s}", .{
        b.install_prefix,
        if (is_windows) ".exe" else "",
    })});
    run_cmd.setCwd(b.path("zig-out/bin"));
    run_cmd.step.dependOn(b.getInstallStep());
    const run_step = b.step("run", "Run Kineti");
    run_step.dependOn(&run_cmd.step);

    // --- `zig build demo` ---
    const demo_cmd = b.addSystemCommand(&.{
        b.fmt("{s}/bin/kineti{s}", .{ b.install_prefix, if (is_windows) ".exe" else "" }),
        "--demo-record",
        "14",
        "raw_demo.mp4",
    });
    demo_cmd.setCwd(b.path("zig-out/bin"));
    demo_cmd.step.dependOn(b.getInstallStep());
    const demo_step = b.step("demo", "Record 14s headless/windowed AI-vs-AI gameplay video");
    demo_step.dependOn(&demo_cmd.step);

    // --- `zig build wasm` ---
    const wasm_cmd = b.addSystemCommand(&.{
        "pwsh",
        "-NoProfile",
        "-ExecutionPolicy",
        "Bypass",
        "-File",
        "scripts/build-wasm.ps1",
    });
    const wasm_step = b.step("wasm", "Build playable Kineti WebAssembly bundle in web/");
    wasm_step.dependOn(&wasm_cmd.step);
}
