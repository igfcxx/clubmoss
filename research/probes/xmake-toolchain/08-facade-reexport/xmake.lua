set_project("probe_facade")
set_languages("cxx26")
add_rules("mode.debug", "mode.release")

target("probe_core")
    set_kind("static")
    add_files("src/core/*.cppm", {public = true})

target("app_a")
    set_kind("binary")
    add_deps("probe_core")
    add_files("src/app_a/main.cpp")
