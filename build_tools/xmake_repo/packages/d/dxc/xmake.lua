package("dxc")

    set_homepage("https://github.com/microsoft/DirectXShaderCompiler/")
    set_description("DirectX Shader Compiler prebuilt library (HLSL -> SPIR-V)")
    set_license("LLVM")

    if is_plat("linux") and is_arch("x86_64") then
        add_urls("https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2405/linux_dxc_2024_05_24.x86_64.tar.gz")
        add_versions("1.8.2405", "85d74a5f7e0ad339cae875b5baab04c38218d6ac33960b75f8780fd9d8447ee9")
    elseif is_plat("windows") and is_arch("x64") then
        add_urls("https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2405/dxc_2024_05_24.zip")
        add_versions("1.8.2405", "8d2656e9523e7b3b7c41159237d74f89cc98034056f61f568b8841da0449c965")
    end

    add_configs("shared", {description = "Using shared binaries.", default = true, type = "boolean", readonly = true})

    on_load(function (package)
        package:add("links", "dxcompiler")
        if package:is_plat("linux") then
            package:add("syslinks", "dl", "pthread")
        end
    end)

    on_install("linux|x86_64", function (package)
        os.cp("include/dxc", package:installdir("include"))
        os.cp("lib/libdxcompiler.so*", package:installdir("lib"))
        os.cp("lib/libdxil.so*", package:installdir("lib"))
        os.cp("bin/dxc", package:installdir("bin"))
        package:addenv("PATH", "bin")
    end)

    on_install("windows|x64", function (package)
        os.cp("bin/x64/*", package:installdir("bin"))
        os.cp("inc/*", package:installdir("include"))
        os.cp("lib/x64/*", package:installdir("lib"))
        package:addenv("PATH", "bin")
    end)

    on_test(function (package)
        os.vrun("dxc -help")
        if package:is_plat("windows") then
            assert(package:has_cxxfuncs("DxcCreateInstance", {includes = {"windows.h", "dxcapi.h"}}))
        elseif package:is_plat("linux") then
            assert(package:has_cxxfuncs("DxcCreateInstance", {includes = {"dxc/dxcapi.h"}}))
        end
    end)
