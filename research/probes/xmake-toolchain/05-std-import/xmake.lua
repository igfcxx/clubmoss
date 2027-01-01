set_project("probe_std_import")
set_languages("cxx26")
add_rules("mode.debug", "mode.release")

target("std_app")
    set_kind("binary")
    add_files("src/*.cppm", "src/*.cpp")
