set_project("clubmoss")
set_version("0.1.0")

add_rules("mode.debug", "mode.release")
set_allowedmodes("debug", "release")
set_languages("cxx26")
set_warnings("all")

add_includedirs("src")

-- doctest is a single header; installing it directly avoids a CMake step for test-only dependency setup.
package("doctest")
    set_kind("library", {headeronly = true})
    set_homepage("https://github.com/doctest/doctest")
    set_description("The fastest feature-rich C++11/14/17/20 single-header testing framework")
    set_license("MIT")

    add_urls("https://github.com/doctest/doctest/archive/refs/tags/$(version).tar.gz")
    add_versions("2.4.12", "73381c7aa4dee704bd935609668cf41880ea7f19fa0504a200e13b74999c2d70")

    on_install(function (package)
        os.mkdir(path.join(package:installdir("include"), "doctest"))
        os.cp("doctest/doctest.h", path.join(package:installdir("include"), "doctest", "doctest.h"))
        os.cp("doctest/doctest.h", path.join(package:installdir("include"), "doctest.h"))
    end)
package_end()

add_requires("doctest 2.4.12")

target("clubmoss_core")
    set_kind("static")
    add_files("src/core/**.cpp")
    add_headerfiles("src/core/**.hpp")
    set_group("libraries")

target("clubmoss")
    set_kind("binary")
    add_deps("clubmoss_core")
    add_files("src/cli/**.cpp")
    set_group("applications")
    set_rundir("$(projectdir)")

target("unit_tests_core")
    set_kind("binary")
    add_deps("clubmoss_core")
    add_files("tests/unit/core/**.cpp")
    add_includedirs("tests")
    add_packages("doctest")
    add_defines("DOCTEST_CONFIG_USE_STD_HEADERS")
    set_group("tests/unit")
    set_rundir("$(projectdir)")

target("e2e_tests_cli")
    set_kind("binary")
    add_deps("clubmoss", "clubmoss_core")
    add_files(
        "tests/e2e/cli/**.cpp",
        "src/cli/io/toml.cpp",
        "src/cli/io/decoders.cpp"
    )
    add_includedirs("tests")
    add_packages("doctest")
    add_defines("DOCTEST_CONFIG_USE_STD_HEADERS")
    set_group("tests/e2e")
    set_rundir("$(projectdir)")

includes("benchmarks/m0")
