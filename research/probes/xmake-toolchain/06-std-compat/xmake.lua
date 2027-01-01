set_project("probe_std_compat")
set_languages("cxx26")
add_rules("mode.debug", "mode.release")
set_policy("build.c++.modules", true)

target("compat_app")
    set_kind("binary")
    add_files("src/*.cpp")
