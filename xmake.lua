set_xmakever("3.0.0")

set_config("commonlib_xbyak", true)

-- CommonLibF4 owns the plugin, install, and package rules.
includes("extern/CommonLibF4")

local plugin_name = "FO4CommunityShaders"
local plugin_version = "0.6.0"
local plugin_version_major, plugin_version_minor, plugin_version_patch =
    plugin_version:match("^(%d+)%.(%d+)%.(%d+)$")

-- Every features/<Name>/src directory is a feature.
local features = {}
for _, directory in ipairs(os.dirs(path.join(os.scriptdir(), "features", "*", "src"))) do
    table.insert(features, path.basename(path.directory(directory)))
end
table.sort(features)

-- Tests enumerate contributions via each feature's ShaderDefines.h.
local generated_defines = path.join("build", ".gens", "TestFeatureShaderDefines")

target("TestFeatureShaderDefines", function()
    set_kind("phony")
    set_default(false)
    set_policy("build.fence", true)

    on_prepare(function()
        local lines = { "#pragma once" }
        for _, feature in ipairs(features) do
            if os.isfile(path.join("features", feature, "src", "ShaderDefines.h")) then
                table.insert(lines, '#include "../../../features/' .. feature .. '/src/ShaderDefines.h"')
            end
        end
        local content = table.concat(lines, "\n") .. "\n"
        local output = path.join(generated_defines, "FeatureShaderDefines.h")
        if not os.isfile(output) or io.readfile(output) ~= content then
            os.mkdir(path.directory(output))
            io.writefile(output, content)
        end
    end)
end)

set_project(plugin_name)
set_version(plugin_version)
set_license("GPL-3.0-or-later")
-- MSVC's C++23 mode exposes a broken branch in the pinned Streamline headers.
set_languages("c++latest")
set_toolchains("msvc")
set_arch("x64")
set_warnings("allextra", "error")
set_encodings("utf-8")
set_runtimes("MD")
add_cxxflags(
    "/EHsc",
    "/permissive-",
    "/Zc:__cplusplus",
    "/Zc:preprocessor",
    "/arch:AVX",
    { force = true }
)
add_ldflags("/WX", { force = true })

add_rules("mode.release", "mode.releasedbg")
add_rules("plugin.vsxmake.autoupdate")

option("tracy", function()
    set_default(false)
    set_description("Enable Tracy profiler instrumentation")
end)

option("nvperf_sdk", function()
    set_default("")
    set_showmenu(true)
    set_description("Nsight Perf SDK folder holding include/nvperf_host.h; empty disables the GPU counter profiler")
end)

option("release_identity", function()
    set_default("")
    set_showmenu(true)
    set_description("Release tag embedded in the build and package filename")
end)

task("release-info", function()
    set_category("plugin")
    on_run("xmake.release_info")
    set_menu {
        usage = "xmake release-info [options]",
        description = "Compute release metadata for the checked-out commit",
        options = {
            { nil, "before", "kv", nil, "Previous push commit" },
            { nil, "dispatch", "k", nil, "Select the stable release channel" },
            { nil, "no-publish", "k", nil, "Build without publishing" },
            { nil, "output", "kv", nil, "Append metadata to this output file" }
        }
    }
end)

-- vcpkg 2026.10.16; xmake's default baseline moves with each xmake release
add_requireconfs("vcpkg::*", {
    configs = { baseline = "9eec002df1cd109f8f104cd966a763daf9751489" }
})

add_requires("vcpkg::detours")
add_requires("vcpkg::directx-headers")
add_requires("vcpkg::directxmath")
add_requires("vcpkg::directxtex")
add_requires("vcpkg::directxtk")
add_requires("vcpkg::effects11")
add_requires("vcpkg::magic-enum")
add_requires("vcpkg::nlohmann-json")
add_requires("vcpkg::tomlplusplus")

if has_config("tracy") then
    add_requires("vcpkg::tracy", {
        configs = { features = { "on-demand" } }
    })
end

rule("fo4cs.directxtk", function()
    on_config(function(target)
        local package = target:pkg("vcpkg::directxtk")
        local includedirs = table.wrap(
            package:get("sysincludedirs") or package:get("includedirs")
        )
        target:add("includedirs", path.join(includedirs[1], "directxtk"))
    end)
end)

-- scripts\fetch-sdks.ps1 stamps each package once all its files are staged.
local sdk_stamps = {
    { dir = "features/Upscaling/Shaders/Upscaling/Streamline", submodule = "extern/Streamline" },
    { dir = "features/Upscaling/Shaders/Upscaling/Streamline/D3D12" }
}

rule("fo4cs.sdk-assets", function()
    on_config(function()
        import("core.base.json")
        for _, sdk in ipairs(sdk_stamps) do
            local file = path.join(os.projectdir(), sdk.dir, ".sdk-stamp.json")
            assert(os.isfile(file), "SDK runtimes are not staged in " .. sdk.dir .. "; run scripts\\fetch-sdks.ps1")
            if sdk.submodule then
                local pinned = os.iorunv("git", { "-C", path.join(os.projectdir(), sdk.submodule), "rev-parse", "HEAD" }):trim()
                local staged = json.loadfile(file).commit
                assert(staged == pinned, format("%s staged runtimes were built from %s, but %s is at %s; run scripts\\fetch-sdks.ps1",
                    sdk.dir, tostring(staged), sdk.submodule, pinned))
            end
        end
    end)
end)

rule("fo4cs.release-package", function()
    on_config(function(target)
        -- Mod managers and Nexus expect F4SE\ and Shaders\ at the archive root.
        target:data_set("commonlib.plugin.package", { prefixdir = "" })
    end)
    after_package(function(target)
        import("xmake.release_package", { rootdir = os.projectdir() }).main(target)
    end)
end)

includes("xmake/shaders.lua")

local generated_include = path.join("build", ".gens", plugin_name)

target(plugin_name .. "Version", function()
    set_kind("phony")
    set_default(false)
    set_policy("build.fence", true)

    on_prepare(function()
        import("core.project.config")

        local describe = "unknown"
        local sha = "unknown"
        if os.isfile(".git") or os.isdir(".git") then
            describe = os.iorunv(
                "git",
                { "describe", "--tags", "--dirty", "--always" }
            ):trim()
            sha = os.iorunv("git", { "rev-parse", "HEAD" }):trim()
        end
        local identity = config.get("release_identity") or ""
        if identity ~= "" then
            assert(identity:match("^v%d+%.%d+%.%d+$") or identity:match("^v%d+%.%d+%.%d+%-dev%.%d+$"),
                "release_identity must be a stable or dev release tag")
            describe = identity
        end
        local variables = {
            BUILD_DESCRIBE = describe,
            BUILD_GIT_SHA = sha,
            PROJECT_NAME = plugin_name,
            PROJECT_VERSION_MAJOR = plugin_version_major,
            PROJECT_VERSION_MINOR = plugin_version_minor,
            PROJECT_VERSION_PATCH = plugin_version_patch
        }

        -- BuildIdentity.h changes every commit; only the TUs that print it include it.
        for _, header in ipairs({ "Plugin.h", "BuildIdentity.h" }) do
            local content = io.readfile(path.join("xmake", header .. ".in"))
            for name, value in pairs(variables) do
                content = content:gsub("@" .. name .. "@", value)
            end

            local output = path.join(generated_include, header)
            if not os.isfile(output) or io.readfile(output) ~= content then
                os.mkdir(path.directory(output))
                io.writefile(output, content)
            end
        end
    end)
end)

target(plugin_name, function()
    set_kind("shared")

    add_rules("commonlibf4.plugin", {
        name = plugin_name,
        author = "northaxosky",
        description = "Community Shaders for Fallout 4",
        plugin_template = "xmake/commonlibf4-plugin.cpp.in"
    })
    add_rules("fo4cs.directxtk", "fo4cs.sdk-assets", "fo4cs.release-package")
    add_deps(plugin_name .. "Version")

    add_files(
        "src/**.cpp",
        "features/*/src/**.cpp",
        "extern/bethesda-devbench/include/DevBenchAPI.cpp"
    )
    local resources = {
        ["src/Menu/Changelog.rc"] = { "CHANGELOG.md" }
    }
    for resource in pairs(resources) do
        add_files(resource, { includedirs = os.projectdir() })
    end

    before_build(function(target)
        -- The resource rule does not track RCDATA payload files.
        for resource, payloads in pairs(resources) do
            local resource_object = target:objectfile(resource)
            for _, payload in ipairs(payloads) do
                if os.isfile(resource_object) and os.mtime(path.join(os.projectdir(), payload)) > os.mtime(resource_object) then
                    os.rm(resource_object)
                end
            end
        end
    end)

    add_headerfiles("src/**.h", "features/*/src/**.h")
    add_includedirs(generated_include, "src", "extern")
    on_load(function(target)
        import("xmake.shared", { rootdir = os.projectdir() }).main(target)
        local sdk = get_config("nvperf_sdk")
        if not sdk or sdk == "" then
            return
        end
        -- The SDK is a login-gated download; its DLL is staged next to the plugin data.
        local library = path.join(sdk, "bin", "x64", "nvperf_grfx_host.lib")
        local runtime = path.join(sdk, "bin", "x64", "nvperf_grfx_host.dll")
        assert(os.isfile(path.join(sdk, "include", "nvperf_host.h")) and os.isfile(library) and os.isfile(runtime),
            "nvperf_sdk lacks include/nvperf_host.h or bin/x64/nvperf_grfx_host.{lib,dll}: " .. sdk)
        target:add("defines", "NVPERF_ENABLED")
        target:add("sysincludedirs", path.join(sdk, "include"))
        target:add("linkdirs", path.directory(library))
        target:add("links", "nvperf_grfx_host")
        target:add("syslinks", "delayimp")
        target:add("shflags", "/DELAYLOAD:nvperf_grfx_host.dll", { force = true })
        target:add("installfiles", runtime, { prefixdir = "F4SE/Plugins/FO4CommunityShaders/NvPerf" })
    end)
    for _, feature in ipairs(features) do
        add_includedirs(path.join("features", feature, "src"))
    end
    add_includedirs(
        "features/Upscaling/src/RCAS",
        "extern/RenderDoc/include",
        "extern/ReShade/include",
        "extern/Streamline/include",
        "extern/Streamline/external/nvapi",
        "extern/bethesda-devbench/include"
    )

    add_packages(
        "vcpkg::detours",
        "vcpkg::directx-headers",
        "vcpkg::directxmath",
        "vcpkg::directxtex",
        "vcpkg::directxtk",
        "vcpkg::effects11",
        "vcpkg::magic-enum",
        "vcpkg::nlohmann-json",
        "vcpkg::tomlplusplus"
    )
    if has_config("tracy") then
        add_packages("vcpkg::tracy")
        add_defines("TRACY_SUPPORT", "TRACY_ENABLE")
    end

    add_linkdirs("extern/Streamline/external/nvapi/amd64")
    add_links("nvapi64")

    add_syslinks(
        "bcrypt",
        "d3dcompiler",
        "d3d12",
        "dxgi",
        "ole32",
        "oleaut32",
        "version"
    )

    add_defines(
        "_WINDOWS",
        "_AMD64_",
        "_UNICODE",
        "UNICODE",
        "COMMONLIB_RUNTIMECOUNT=3",
        "ENABLE_ENB_EXTENDER"
    )
    if is_mode("release", "releasedbg") then
        -- The LTO policy appends a full -LTCG that overrides incremental codegen.
        add_cxflags("/GL", { force = true })
        add_shflags("/LTCG:INCREMENTAL", { force = true })
    end

    set_pcxxheader("src/PCH.h")

    add_deps("ShaderStage")
    add_installfiles("package/(**)|Shaders/**", { prefixdir = "." })
    add_installfiles("build/ShaderStage/(Shaders/**)", { prefixdir = "." })
    add_installfiles("features/Upscaling/(Shaders/Upscaling/Streamline/**)|**.sdk-stamp.json",
        { prefixdir = "." })
    add_installfiles("LICENSE", "EXCEPTIONS.md", { prefixdir = "." })
    add_installfiles("extern/AntiLag2-SDK/LICENSE-AMD-AntiLag2-MIT.txt",
        { prefixdir = "F4SE/Plugins/FO4CommunityShaders/Licenses" })
end)

-- Host tests remain ordinary, non-default C++ executable targets.
add_includedirs(
    "src",
    "extern/CommonLibF4/lib/dearmoddingui-api/include"
)

target("FeatureConfigTests", function()
    set_kind("binary")
    set_default(false)
    set_group("unit")
    add_files(
        "tests/FeatureConfigTests.cpp",
        "tests/SkinMaterialTests.cpp",
        "tests/TruePbrTests.cpp",
        "features/LightLimitFix/src/Authoring/LightAuthoring.cpp",
        "features/Skin/src/SkinMaterial.cpp",
        "features/TruePBR/src/Format/PbrJson.cpp",
        "features/TruePBR/src/Format/PbrValidation.cpp",
        "features/TruePBR/src/MaterialRegistry.cpp",
        "src/Settings/FeatureConfig.cpp",
        "src/Settings/KeyedSection.cpp",
        "src/Settings/PresetFile.cpp",
        "src/Settings/PresetPictures.cpp",
        "src/Settings/RowFields.cpp",
        "src/Settings/SceneOverrides.cpp"
    )
    add_headerfiles(
        "src/Settings/FeatureConfig.h",
        "src/Settings/FeatureKeys.h",
        "features/Skin/src/SkinMaterial.h",
        "features/Skin/src/SkinSettings.h",
        "features/TruePBR/src/Format/PbrDecoded.h",
        "features/TruePBR/src/Format/PbrJson.h",
        "features/TruePBR/src/Format/PbrMaterial.h",
        "features/TruePBR/src/Format/PbrSchema.h",
        "features/TruePBR/src/Format/PbrValidation.h",
        "features/TruePBR/src/MaterialRegistry.h"
    )
    add_defines('FO4CS_TRUEPBR_TEST_DATA="' .. (path.join(os.projectdir(), "tests", "data", "truepbr"):gsub("\\", "/")) .. '"')
    for _, feature in ipairs(features) do
        add_includedirs("features/" .. feature .. "/src")
    end
    add_packages("spdlog", "vcpkg::nlohmann-json", "vcpkg::tomlplusplus")
    add_tests("FeatureConfig")
end)

target("AgilityBootstrapTests", function()
    set_kind("binary")
    set_default(false)
    set_group("unit")
    add_files(
        "tests/AgilityBootstrapTests.cpp",
        "features/Upscaling/src/AgilityBootstrap.cpp"
    )
    add_headerfiles("features/Upscaling/src/AgilityBootstrap.h")
    add_includedirs("src", "features/Upscaling/src")
    add_packages("vcpkg::directx-headers")
    add_syslinks("d3d12", "dxgi", "ole32", "version")
    add_tests("AgilityBootstrap", {
        runargs = {
            "--agility",
            path.join(os.projectdir(), "features/Upscaling/Shaders/Upscaling/Streamline/D3D12")
        }
    })
end)
-- Each test binary carries its own d3dcompiler_47.dll (exe-dir lookup).
local function stage_shader_compiler(target)
    local source = target:values("fo4cs.identity_compiler")
    if source then
        source = path.join(os.projectdir(), source)
        assert(os.isfile(source), "Shader compiler requires " .. source .. "; run scripts\\fetch-sdks.ps1")
    else
        local vcvars = target:toolchain("msvc"):config("vcvars")
        local sdkdir = os.getenv("WindowsSdkDir") or (vcvars and vcvars.WindowsSdkDir)
        assert(sdkdir, "Cannot locate Windows SDK for the pinned shader compiler")
        source = path.join(sdkdir, "bin", "10.0.26100.0", "x64", "d3dcompiler_47.dll")
        assert(os.isfile(source), "Shader compiler requires SDK bin/10.0.26100.0/x64/d3dcompiler_47.dll")
    end
    os.cp(source, target:targetdir())
end

target("ShaderTestSupport", function()
    set_kind("object")
    set_default(false)
    add_files(
        "src/Utils/BCryptHash.cpp",
        "src/Utils/CSSha256.cpp",
        "src/Utils/ShaderCompile.cpp",
        "src/Utils/ShaderCache/CacheRecord.cpp",
        "src/Utils/ShaderCache/CacheStorage.cpp",
        "src/Utils/ShaderCache/CompilerIdentity.cpp",
        "src/Utils/ShaderCache/DependencyTrace.cpp",
        "src/Utils/ShaderCache/RevalidationContext.cpp",
        "src/Utils/ShaderCache/ShaderCache.cpp",
        "src/Utils/ShaderCache/ShaderRecipe.cpp",
        "src/Utils/ShaderCache/SourceCompile.cpp"
    )
    add_headerfiles("src/Utils/CSSha256.h", "src/Utils/ShaderCompile.h", "src/Utils/ShaderCache/*.h")
    add_syslinks("bcrypt", "d3dcompiler", "version", { public = true })
end)

-- Local default; an explicit FO4CS_SHADER_TEST_CACHE wins.
local function use_shader_test_cache()
    if not os.getenv("FO4CS_SHADER_TEST_CACHE") then
        set_runenv("FO4CS_SHADER_TEST_CACHE", path.join(os.projectdir(), ".shader-test-cache"))
    end
end

-- Hang guard: a cold CI compile of every variant runs about ten minutes.
local shader_test_timeout = 1800000

-- The two gates differ only in the DLL loaded beside the executable.
target("StockShaderIdentityObjects", function()
    set_kind("object")
    set_default(false)
    add_deps("TestFeatureShaderDefines")
    add_files(
        "tests/StockShaderIdentityTests.cpp",
        "tests/ShaderABIChecks.cpp",
        "src/Render/ShaderFamilyDescriptor.cpp",
        "src/Render/ShaderInjectionCompileRequest.cpp",
        "src/Render/ShaderVariantRecipe.cpp",
        "tests/StockShaderTable.cpp",
        "tests/CSSha1.cpp"
    )
    add_defines("NOMINMAX", 'FO4CS_TEST_SHADER_DIR="' .. (path.join(os.projectdir(), "tests", "shaders"):gsub("\\", "/")) .. '"')
    add_includedirs(generated_defines, "features/ScreenSpaceGI/src", "features/SubsurfaceScattering/src")
    add_packages("spdlog", "vcpkg::directxmath", "vcpkg::tomlplusplus", { public = true })
end)

-- A nil compiler selects the pinned Windows SDK copy; otherwise it is a project-relative path.
local function stock_shader_identity_target(name, compiler, tests)
    target(name, function()
        set_kind("binary")
        set_default(false)
        set_group("shaders")
        set_targetdir("$(builddir)/$(plat)/$(arch)/$(mode)/" .. name)
        add_deps("ShaderStage", "ShaderTestSupport", "StockShaderIdentityObjects")
        use_shader_test_cache()
        set_values("fo4cs.identity_compiler", compiler)
        after_build(stage_shader_compiler)
        for test, spec in pairs(tests) do
            add_tests(test, {
                runargs = {
                    path.join(os.projectdir(), "build/ShaderStage/Shaders"),
                    path.join(os.projectdir(), "tests/data", spec.file),
                    spec.mode
                },
                run_timeout = shader_test_timeout
            })
        end
    end)
end

stock_shader_identity_target("StockShaderIdentityTests", nil, {
    StockShaderIdentityAE = { file = "stock-shader-identity-AE.tsv" },
    FeatureShaderCompileAE = { file = "stock-shader-identity-AE.tsv", mode = "--features-on" },
    FeatureShaderIsolatedAE = { file = "stock-shader-identity-AE.tsv", mode = "--features-isolated" },
    -- OG recipes compile at runtime with the system compiler, so feature coverage uses it too.
    FeatureShaderCompileOG = { file = "stock-shader-identity-OG.tsv", mode = "--features-on" }
})

-- The compiler OG 1.10.163 shipped with; staged by scripts\fetch-sdks.ps1, never packaged.
stock_shader_identity_target("StockShaderIdentityOGTests", "build/tools/d3dcompiler-6.3.9600.16384/d3dcompiler_47.dll", {
    StockShaderIdentityOG = { file = "stock-shader-identity-OG.tsv" }
})

-- Compiles every runtime feature shader variant against the staged tree.
target("RuntimeShaderTests", function()
    set_kind("binary")
    set_default(false)
    set_group("shaders")
    set_targetdir("$(builddir)/$(plat)/$(arch)/$(mode)/RuntimeShaderTests")
    add_deps("ShaderStage", "ShaderTestSupport")
    use_shader_test_cache()
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
    add_defines('FO4CS_TEST_SHADER_DIR="' .. (path.join(os.projectdir(), "tests", "shaders"):gsub("\\", "/")) .. '"')
    add_files("tests/RuntimeShaderTests.cpp")
    add_syslinks("d3d11", "dxguid")
    add_packages("vcpkg::directxmath")
    after_build(stage_shader_compiler)
    add_tests("RuntimeShaderCompile", {
        runargs = { path.join(os.projectdir(), "build/ShaderStage/Shaders") },
        run_timeout = shader_test_timeout
    })
end)

target("WorldShaderTests", function()
    set_kind("binary")
    set_default(false)
    set_group("shaders")
    set_targetdir("$(builddir)/$(plat)/$(arch)/$(mode)/WorldShaderTests")
    add_deps("ShaderStage", "ShaderTestSupport")
    use_shader_test_cache()
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
    add_defines('FO4CS_TEST_SHADER_DIR="' .. (path.join(os.projectdir(), "tests", "shaders"):gsub("\\", "/")) .. '"')
    add_files("tests/WorldShaderTests.cpp", "tests/RaysTests.cpp", "features/Effects11/src/Rays.cpp")
    add_syslinks("d3d11", "dxguid")
    add_packages("vcpkg::directxmath")
    after_build(stage_shader_compiler)
    add_tests("WorldShaders", {
        runargs = { path.join(os.projectdir(), "build/ShaderStage/Shaders") },
        run_timeout = shader_test_timeout
    })
end)

target("ShaderCacheTests", function()
    set_kind("binary")
    set_default(false)
    set_group("unit")
    add_deps("ShaderTestSupport")
    add_files("tests/ShaderCacheTests.cpp", "src/Render/ShaderVariantCompilation.cpp")
    add_syslinks("d3d11")
    add_tests("ShaderCache")
end)

-- Runs the Effects11 chain on a WARP device. Engine singletons are test memory behind the
-- Address Library lookup, and the framework accessors the chain calls are test doubles.
target("Effects11Tests", function()
    set_kind("binary")
    set_default(false)
    set_group("unit")
    -- The preset library is found beside the executing module, as it is beside the plugin in a mod folder.
    set_targetdir("$(builddir)/$(plat)/$(arch)/$(mode)/Effects11Tests/F4SE/Plugins")
    add_rules("fo4cs.directxtk")
    add_deps("ShaderStage", "ShaderTestSupport", "commonlibf4", plugin_name .. "Version")
    add_files(
        "tests/Effects11Tests.cpp",
        "tests/Effects11TestEngine.cpp",
        "tests/Effects11Tests.rc",
        "src/Render/RendererContext.cpp",
        "features/Effects11/src/**.cpp|Effects11.cpp|Rays.cpp|Editor/Effects11Editor.cpp",
        "extern/community-shaders-shared/src/Profiler.cpp",
        "src/Utils/Bitmap.cpp",
        "src/Utils/FileSystem.cpp",
        "src/Utils/Format.cpp"
    )
    add_includedirs(
        generated_include,
        "extern",
        "features/Effects11/src",
        "extern/community-shaders-shared/src"
    )
    add_packages(
        "vcpkg::detours",
        "vcpkg::directx-headers",
        "vcpkg::directxmath",
        "vcpkg::directxtex",
        "vcpkg::directxtk",
        "vcpkg::effects11",
        "vcpkg::magic-enum",
        "vcpkg::nlohmann-json",
        "vcpkg::tomlplusplus"
    )
    add_syslinks("bcrypt", "d3dcompiler", "d3d11", "dxgi", "ole32", "oleaut32", "runtimeobject", "version", "windowscodecs")
    add_defines("_WINDOWS", "_AMD64_", "_UNICODE", "UNICODE", "COMMONLIB_RUNTIMECOUNT=3", "ENABLE_ENB_EXTENDER")
    set_pcxxheader("src/PCH.h")
    after_build(stage_shader_compiler)
    add_tests("Effects11", {
        runargs = { path.join(os.projectdir(), "build/ShaderStage/Shaders") },
        run_timeout = 600000
    })
end)
