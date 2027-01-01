# Xmake module toolchain probes

Minimal, self-contained reproductions for ticket 01. Findings are in
`.scratch/cpp-modules-milestone/research/01-xmake-module-toolchain.md` (also on this branch).
Nothing here is production code; `build/` and `.xmake/` are ignored.

## Running one probe

```powershell
$env:Path = 'D:\Applications\env\xmake;D:\Applications\env\mingw64\bin;' + $env:Path
$env:XMAKE_STATS = 'false'    # this machine: avoids the detached stats child holding redirected stdout
cd research\probes\xmake-toolchain\<probe>
xmake f -P . -c -y -m debug --toolchain=mingw --sdk=D:\Applications\env\mingw64
xmake -P . -v
```

Always pass `-P .` (the probes are nested below the worktree's own `xmake.lua`) and repeat
`--toolchain=mingw --sdk=D:\Applications\env\mingw64` on every reconfigure that changes mode.

| Probe | What it shows |
| --- | --- |
| `01-basic` | interface `.cppm` + primary implementation `.cpp` + `import` from `main.cpp` |
| `02-library` | static module library (`{public=true}`) with two consumers; incremental and mode-switch builds |
| `03-partitions-single-target` | named partitions (`probe.core:types`, `probe.core:ops`) + primary + main in one target |
| `04-partition-across-targets` | partitions re-exported from a static library to two apps (default reuse) |
| `04b-partition-impl-unit` | expected failure: `.cpp` partition implementation unit → `duplicate module name detected` |
| `05-std-import` | `import std;` in a module and in main |
| `06-std-compat` | `import std.compat;` in a `.cpp`-only target; needs `set_policy("build.c++.modules", true)` |
| `07-doctest` | four doctest/doctest-module variants; targets use `-Wl,--allow-multiple-definition`; `t_project_include` intentionally fails to compile (import before include) |
| `08-facade-reexport` | top-level modules re-exported through a facade module across a target boundary |
| `09-cli-layout` | CLI support static library + thin executable + e2e test linking support and spawning the exe |

`07-doctest` target names: `t_include_project`, `t_include_std`, `t_project_include`,
`t_nodefine_include_std`. Build/run individually, e.g. `xmake -P . t_include_std` then
`build\windows\x64\debug\t_include_std.exe`.

## Deliberate edits from the failed first attempts

- `03`, `04`, `08`: `types.cppm` initially lacked `export` on `namespace probe`. Non-exported
  declarations are not visible through `export import :types;`. Fixed with `export namespace`.
- `07`: doctest's header must be included before module imports; adding
  `-Wl,--allow-multiple-definition` works around the GCC 16.2 C++26 static-libstdc++
  duplicate-definition link error (documented in findings §5).
- `04b`: intentionally retained as the failing partition-implementation-unit probe.
- `06`: intentionally contains `set_policy("build.c++.modules", true)`; without it a `.cpp`-only
  target that uses `import` is not module-enabled.
