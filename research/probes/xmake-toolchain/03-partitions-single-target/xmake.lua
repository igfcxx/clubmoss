set_project("probe_partitions_single_target")
set_languages("cxx26")
add_rules("mode.debug", "mode.release")

target("partitions_app")
    set_kind("binary")
    add_files("src/*.cppm", "src/*.cpp")
