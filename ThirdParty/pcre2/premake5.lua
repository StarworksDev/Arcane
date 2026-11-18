-- PCRE2 premake5 build script (Arcane text editor, spec 2026-10-07 s4.2)
-- PCRE2 10.49: BSD-3-Clause WITH PCRE2-exception (LICENCE.md); the JIT
-- compiler (deps/sljit) is BSD-2-Clause (deps/sljit/LICENSE).
-- One library: 8-bit code units, Unicode, JIT. src/config.h, include/pcre2.h
-- and src/pcre2_chartables.c are the distributed .generic/.dist templates,
-- copied unmodified; config.h.generic leaves every SUPPORT_* macro
-- undefined, so the defines below ARE the configuration (NON-AUTOTOOLS-BUILD
-- step 1). pcre2_jit_compile.c #includes the sljit sources itself
-- ("../deps/sljit/sljit_src/sljitLir.c"); they are never compiled on their own.
-- Tri-platform: sljit picks its backend at compile time (SLJIT_CONFIG_AUTO:
-- x64 on Windows/Linux, arm64 on the macOS runners, where it maps code with
-- MAP_JIT), so no platform filter is needed beyond the MSVC warning below;
-- the workspace's `pic "On"` (system:not windows) makes the library linkable
-- into libArcaneText.so / .dylib, and module_defaults links pthread there.
-- Built in the modular layout only (premake5.lua): its one consumer,
-- ArcaneText, is an Editor module, which the monolithic layout never builds.

project "pcre2"
    kind "StaticLib"
    language "C"
    location(THIRDPARTY_PROJECT_LOCATION or ".")
    staticruntime(THIRDPARTY_STATICRUNTIME or "on")

    targetdir ("bin/" .. outputdir .. "/%{prj.name}")
    objdir    ("bin-int/" .. outputdir .. "/%{prj.name}")

    files {
        "src/pcre2_auto_possess.c",
        "src/pcre2_chartables.c",
        "src/pcre2_chkdint.c",
        "src/pcre2_compile.c",
        "src/pcre2_compile_cgroup.c",
        "src/pcre2_compile_class.c",
        "src/pcre2_config.c",
        "src/pcre2_context.c",
        "src/pcre2_convert.c",
        "src/pcre2_dfa_match.c",
        "src/pcre2_error.c",
        "src/pcre2_extuni.c",
        "src/pcre2_find_bracket.c",
        "src/pcre2_jit_compile.c",
        "src/pcre2_maketables.c",
        "src/pcre2_match.c",
        "src/pcre2_match_data.c",
        "src/pcre2_match_next.c",
        "src/pcre2_newline.c",
        "src/pcre2_ord2utf.c",
        "src/pcre2_pattern_info.c",
        "src/pcre2_script_run.c",
        "src/pcre2_serialize.c",
        "src/pcre2_string_utils.c",
        "src/pcre2_study.c",
        "src/pcre2_substitute.c",
        "src/pcre2_substring.c",
        "src/pcre2_tables.c",
        "src/pcre2_ucd.c",
        "src/pcre2_valid_utf.c",
        "src/pcre2_xclass.c",
        "src/*.h",
        "include/pcre2.h",
    }

    includedirs { "src", "include" }

    defines {
        "HAVE_CONFIG_H",
        "PCRE2_CODE_UNIT_WIDTH=8",
        "PCRE2_STATIC",
        "SUPPORT_PCRE2_8",
        "SUPPORT_UNICODE",
        "SUPPORT_JIT",
        "_CRT_SECURE_NO_WARNINGS",
    }

    -- C4267 (size_t -> uint32_t) fires once, in pcre2_dfa_match.c's
    -- frame bookkeeping (trial build 2026-10-07); upstream code, benign.
    filter "system:windows"
        disablewarnings { "4267" }   -- MSVC-numbered: never passed to GCC/Clang as -Wno-4267
    filter {}

    filter "system:windows"
        systemversion "latest"

    filter "configurations:Debug"
        runtime "Debug"
        symbols "on"

    filter "configurations:Release"
        runtime "Release"
        optimize "on"
        defines { "NDEBUG" }

    filter "configurations:Dist"
        runtime "Release"
        optimize "on"
        defines { "NDEBUG" }
