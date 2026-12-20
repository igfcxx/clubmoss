-- Benchmark-only stage probe. Not part of the default product build.
target("m0_stage_probe")
    set_default(false)
    set_kind("binary")
    add_deps("clubmoss_core")
    add_files(
        "probe.cpp",
        "../../src/cli/args/args.cpp",
        "../../src/cli/io/toml.cpp",
        "../../src/cli/io/decoders.cpp",
        "../../src/cli/report/report.cpp",
        "../../src/cli/report/writer.cpp"
    )
    add_includedirs("../../src")
    set_languages("cxx26")
    set_warnings("all")
    set_group("benchmarks")
    set_rundir("$(projectdir)")
