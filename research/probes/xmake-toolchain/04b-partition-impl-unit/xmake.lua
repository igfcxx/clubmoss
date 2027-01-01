set_project("probe_library")
set_languages("cxx26")
add_rules("mode.debug", "mode.release")


target("probe_core")
    set_kind("static")
    add_files("src/core/*.cppm", {public = true})
    add_files("src/core/*.cpp")

target("app_a")
    set_kind("binary")
    add_deps("probe_core")
    add_files("src/app_a/main.cpp")

target("app_b")
    set_kind("binary")
    add_deps("probe_core")
    add_files("src/app_b/main.cpp")
