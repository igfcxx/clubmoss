set_project("probe_basic")
set_languages("cxx26")

target("say")
    set_kind("binary")
    add_files("src/*.cpp", "src/*.cppm")
