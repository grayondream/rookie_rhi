set_languages("c++20")
add_rules("mode.debug", "mode.release")
set_warnings("all", "extra", "pedantic")
set_encodings("utf-8")
set_rundir("$(projectdir)")

add_repositories("rookie-rhi-repo build_tools/xmake_repo")
add_requires("gtest v1.17.0")
add_requires("imgui v1.92.9")
add_requires("dxc 1.8.2405")
add_requires("spirv-cross 1.3.268+0")

option("rookie_base_mode")
    set_default("submodule")
    set_values("submodule", "artifact")
    set_showmenu(true)
    set_description("rookie_base integration mode: submodule (build together) or artifact (prebuilt install prefix)")
option_end()

option("rookie_base_dir")
    set_default("")
    set_showmenu(true)
    set_description("rookie_base source directory (submodule) or install prefix (artifact); overrides default thirdparty/rookie_base")
option_end()

local function resolve_project_path(dir)
    if path.is_absolute(dir) then
        return dir
    end
    return path.join(os.projectdir(), dir)
end

local base_mode = get_config("rookie_base_mode") or "submodule"
local base_dir = get_config("rookie_base_dir") or ""
if base_dir == "" then
    base_dir = os.getenv("ROOKIE_BASE_DIR") or ""
end

local base_include_dir = nil
local base_lib_dir = nil
local base_ready = false
local base_error = nil
if base_mode == "submodule" then
    local submodule_include = base_dir ~= "" and base_dir or "thirdparty/rookie_base"
    local submodule_dir = resolve_project_path(submodule_include)
    if not os.isfile(path.join(submodule_dir, "xmake.lua")) then
        base_error = string.format(
            "rookie_base submodule not found at %s; run 'git submodule update --init --recursive'",
            submodule_dir)
    else
        includes(submodule_include)
        -- Keep the dependency out of rookie_rhi's install prefix; users can install
        -- rookie_base separately or consume a prebuilt artifact prefix.
        target("rookie_base")
            on_install(function (target)
            end)
        base_ready = true
    end
elseif base_mode == "artifact" then
    if base_dir == "" then
        base_error = "rookie_base artifact mode requires --rookie_base_dir=<prefix> or ROOKIE_BASE_DIR"
    else
        local artifact_dir = resolve_project_path(base_dir)
        base_include_dir = path.join(artifact_dir, "include")
        base_lib_dir = path.join(artifact_dir, "libs")
        if not os.isfile(path.join(base_include_dir, "error/status.h")) then
            base_error = string.format(
                "rookie_base headers not found under %s (expected include/error/status.h)",
                artifact_dir)
        elseif not os.isdir(base_lib_dir) then
            base_error = string.format(
                "rookie_base library directory not found under %s (expected libs/)", artifact_dir)
        else
            base_ready = true
        end
    end
else
    base_error = string.format(
        "invalid rookie_base_mode '%s' (expected 'submodule' or 'artifact')", base_mode)
end

local function validate_rookie_base(target)
    if base_error then
        raise(base_error)
    end
end

target("rookie_rhi")
    set_kind("shared")
    add_defines("RHI_BUILD_SHARED")
    add_defines("RHI_USE_SHARED", {public = true})
    on_config(validate_rookie_base)
    if base_ready and base_mode == "submodule" then
        add_deps("rookie_base")
    elseif base_ready and base_mode == "artifact" then
        add_includedirs(base_include_dir, {public = true})
        add_linkdirs(base_lib_dir, {public = true})
        add_links("rookie_base", {public = true})
    end
    add_includedirs("src", {public = true})
    add_includedirs("src/backends/gl/khronos")
    add_packages("dxc", "spirv-cross")
    add_defines("RHI_ENABLE_PERF_MARKERS=1", {public = true})
    add_defines('RHI_DXC_PACKAGE_VERSION="1.8.2405"')
    add_files("src/rhi_status_bridge.cpp")
    add_files("src/core/*.cpp")
    add_files("src/backends/*.cpp")
    add_files("src/backends/vulkan/*.cpp")
    add_files("src/backends/gl/*.cpp")
    add_files("src/backends/stub/*.cpp")
    add_headerfiles(
        "src/rhi_c.h",
        "src/rhi_types.h",
        "src/rhi_device.h",
        "src/rhi_sync.h",
        "src/rhi_resource.h",
        "src/rhi_command.h",
        "src/rhi_shader.h",
        "src/rhi_render.h",
        "src/rhi_perf.h",
        {rootdir = "src"})
    set_prefixdir("/", {includedir = "include", libdir = "libs"})
    if is_plat("linux") then
        add_shflags("-l:libvulkan.so.1", "-l:libEGL.so.1", "-l:libGL.so.1", {force = true})
        add_rpathdirs("$ORIGIN")
        add_syslinks("dl", "pthread")
    elseif is_plat("windows") then
        add_syslinks("vulkan-1", "opengl32", "user32", "gdi32")
    end
    after_build(function (target)
        local pkgs = target:pkgs()
        if not (pkgs and pkgs.dxc) then
            return
        end
        local dxc_root = pkgs.dxc:installdir()
        local dstdir = path.directory(target:targetfile())
        if is_plat("linux") then
            os.cp(path.join(dxc_root, "lib", "libdxcompiler.so*"), dstdir)
            os.cp(path.join(dxc_root, "lib", "libdxil.so*"), dstdir)
        elseif is_plat("windows") then
            os.cp(path.join(dxc_root, "bin", "*.dll"), dstdir)
        end
    end)
    after_install(function (target)
        local pkgs = target:pkgs()
        if not (pkgs and pkgs.dxc) then
            return
        end
        local dxc_root = pkgs.dxc:installdir()
        local dstdir = path.join(target:installdir(), "libs")
        if is_plat("linux") then
            os.cp(path.join(dxc_root, "lib", "libdxcompiler.so*"), dstdir)
            os.cp(path.join(dxc_root, "lib", "libdxil.so*"), dstdir)
        elseif is_plat("windows") then
            os.cp(path.join(dxc_root, "bin", "*.dll"), dstdir)
        end
    end)

target("rookie_rhi_tests")
    set_kind("binary")
    on_config(validate_rookie_base)
    add_deps("rookie_rhi")
    if base_ready and base_mode == "artifact" then
        add_includedirs(base_include_dir)
        add_linkdirs(base_lib_dir)
        add_links("rookie_base")
    end
    add_packages("gtest", "imgui")
    add_includedirs("src", {public = true})
    add_defines("RHI_ENABLE_PERF_MARKERS=1")
    add_files("tests/**.cpp")
    remove_files("tests/fuzz/fuzz_standalone.cpp")
    remove_files("tests/fuzz/fuzz_libfuzzer.cpp")
    add_syslinks("pthread")
    if is_plat("linux") then
        add_ldflags("-l:libvulkan.so.1", {force = true})
    end
    on_install(function (target)
    end)

target("rookie_rhi_fuzzletest")
    set_kind("binary")
    on_config(validate_rookie_base)
    add_deps("rookie_rhi")
    if base_ready and base_mode == "artifact" then
        add_includedirs(base_include_dir)
        add_linkdirs(base_lib_dir)
        add_links("rookie_base")
    end
    add_includedirs("src", {public = true})
    add_defines("RHI_ENABLE_PERF_MARKERS=1")
    add_files("tests/fuzz/fuzz_engine.cpp")
    add_files("tests/fuzz/fuzz_standalone.cpp")
    add_syslinks("pthread")
    if is_plat("linux") then
        add_ldflags("-l:libvulkan.so.1", {force = true})
    end
    on_install(function (target)
    end)
