# 01 — Xmake 3.1.1 + MinGW GCC 16.2 C++ modules: findings

Scope: ticket 01. Everything below was observed on the throwaway branch
`research/cpp-module-toolchain` in `.worktrees/research-toolchain`, using only the
pinned toolchain. No production file was changed. Minimal probe projects and their
full sources are in `research/probes/xmake-toolchain/` on that branch.

## Toolchain and how the probes were run

| Item | Value |
| --- | --- |
| Xmake | `xmake v3.1.1+HEAD.3ba37a0d4` (`D:\Applications\env\xmake\xmake.exe`) |
| Compiler | GCC 16.2.0, `x86_64-w64-mingw32`, at `D:\Applications\env\mingw64\bin\g++.exe` |
| Language setting | `set_languages("cxx26")` → `-std=c++26` on every probe |
| Platform | Windows x64 |

Every probe was configured and built from its own directory with:

```powershell
$env:Path = 'D:\Applications\env\xmake;D:\Applications\env\mingw64\bin;' + $env:Path
$env:XMAKE_STATS = 'false'   # this machine: otherwise the detached stats child can hold redirected stdout
xmake f -P . -c -y -m debug --toolchain=mingw --sdk=D:\Applications\env\mingw64
xmake -P . -v
```

Two environment-only pitfalls, both observed:

- **`-P .` matters in the probes.** They are nested below the worktree's own `xmake.lua`.
  Without `-P .`, Xmake found the outer project and built that instead. This is a probe-layout
  issue, not a project issue.
- **Repeat `--toolchain=mingw --sdk=D:\Applications\env\mingw64` on every reconfigure that
  changes mode.** Running `xmake f -P . -m release -y` without them silently selected MSVC
  (Visual Studio Build Tools is installed on this machine); the next build then fails.

Xmake source read for the mechanics: the installed Lua tree at
`D:\Applications\env\xmake\rules\c++\modules\` and `modules\core\tools\gcc.lua`.
Official docs used: [Xmake C++ modules examples](https://xmake.io/examples/cpp/cxx-modules),
[Xmake built-in policies](https://xmake.io/api/description/builtin-policies).

## Verdict at a glance

- Named modules, implementation units, module partitions, facade re-exports and
  `{public = true}` static libraries **all work** with Xmake 3.1.1 + GCC 16.2 in this
  environment, including across target boundaries with the default BMI reuse.
- `import std;` works **out of the box**. The claim that
  `g++ -print-file-name=libstdc++.modules.json` returns `libstdc++` instead of a path is a
  PowerShell quoting artifact; Xmake resolves the manifest itself. The default std policy
  still costs a ~33 MB BMI and ~6 s on a first module build of a target.
- **Doctest + `cxx26` does not link as-is on this toolchain**, independently of modules:
  GCC 16.2's C++26 `constexpr` exception definitions in headers collide with the prebuilt
  static `libstdc++.a(cow-stdexcept.o)` that doctest pulls in. A project-local workaround
  (`-Wl,--allow-multiple-definition`) was verified with modules, `import std;` and passing
  doctest cases. Details and alternatives are in section 5.
- A single `clubmoss_cli_support` static library that owns the CLI modules + a thin
  `clubmoss` main is sufficient: both the exe and the e2e test reuse its BMIs, and the e2e
  test can still launch `clubmoss.exe` resolved next to the test binary.

## 1. Recognition and compilation of module units

Source: `rules\c++\modules\xmake.lua` defines rule `c++.build.modules` for the extensions
`.cppm .ccm .cxxm .c++m .mpp .mxx .ixx`. The C++ build rule (`rules\c++\xmake.lua`) depends
on `c++.build.modules`; it is auto-enabled for a C++ target that has module sources or
depends on a target that does. **No explicit `add_rules("c++.build.modules")` is needed.**
`rules\c++\modules\config.lua` disables the scanner/builder again when neither the target nor
its deps contain modules.

- Use `.cppm` for module interface units (primary and partitions) and ordinary `.cpp` for
  implementation units. The file name is free: `greeter.cppm` provides
  `export module probe.greeter;`, `core.cppm` provides `export module probe.core;`.
- A primary implementation unit is a `.cpp` containing `module M;` (probe 01:
  `probe.greeter` declared in `greeter.cppm`, defined in `greeter_impl.cpp`; probe 02/04:
  `module probe.core;` in `core_impl.cpp`). This works.
- **A separate implementation unit for a module partition fails** (`.cpp` containing
  `module M:P;`). See section 3.
- An implementation unit must be listed in `add_files` explicitly, like every source. Xmake
  does no implicit directory pickup:

```lua
target("probe_core")
    set_kind("static")
    add_files("src/core/*.cppm", {public = true})
    add_files("src/core/*.cpp")
```

- `set_languages("cxx26")` produces `-std=c++26`. For module-enabled GCC targets the module
  rule itself adds `-fmodules` and (GCC ≥ 15, `gcc\support.lua`) the forced define
  `-D_GLIBCXX_USE_CXX11_ABI=1`. Do not set either by hand. A real module compile line from
  probe 02 (trimmed):

```
x86_64-w64-mingw32-g++ -c -m64 -g -O0 -std=c++26 -fexceptions -fmodules
  -D_GLIBCXX_USE_CXX11_ABI=1
  -fmodule-mapper=C:\Users\sun\AppData\Local\Temp\.xmake\270101\<hash>\core.cppm.mapper.txt
  -x c++ -fmodules -o build\.objs\probe_core\windows\x64\debug\src\core\core.cppm.obj src\core\core.cppm
```

- **A target with only `.cpp` files that uses `import` must opt in.** Without any `.cppm`
  in the target and no module dependency, the module rule stays off and the compiler is not
  passed `-fmodules`. Probe 06 (`main.cpp` containing only `import std.compat;`) failed with
  `error: src\main.cpp:1:1: error: 'import' is not a type name` until its `xmake.lua` got
  `set_policy("build.c++.modules", true)`; then it built and ran. A target that depends on a
  module library is module-enabled via `add_deps` automatically (probe 02 consumers, probe
  09 CLI/main and e2e).
- Xmake's module config also disables unity builds and ccache for module targets; module
  dependency scanning is P1689 JSON from `g++ -E ... -fdeps-format=p1689r5 -fdeps-file=...`
  (`gcc\scanner.lua`). GCC's two-phase compilation support is reported false, so the build
  is onephase (`gcc\support.lua`, `gcc\builder.lua`).

## 2. Static library module export, BMI propagation, incremental builds, modes

Probe 02 (`02-library`) is the model:

```lua
target("probe_core")
    set_kind("static")
    add_files("src/core/*.cppm", {public = true})
    add_files("src/core/*.cpp")

target("app_a")                     -- app_b is identical with its own main.cpp
    set_kind("binary")
    add_deps("probe_core")
    add_files("src/app_a/main.cpp")
```

`{public = true}` on the dependency's module interface files is what lets `add_deps`
consumers import them (Xmake docs; `rules\c++\modules\scanner.lua` checks
`support.is_public(dep, sourcefile)`). No install step, include directory, or extra module
flag is needed for `import probe.core;`.

Observed on a clean debug build (9.1 s wall):

- Both apps print `app_a: item=21 doubled=42 version=2` and
  `app_b: item=5 doubled=10 version=2`.
- Only the library target has a module cache:
  `build\.gens\probe_core\windows\x64\debug\rules\bmi\cache\interfaces\<hash>\probe.core.gcm`
  (~2 KB) plus `std.gcm`. `app_a`/`app_b` have no own `.gens\...\*.gcm`. With default
  `build.c++.modules.reuse=true` the consumers reuse the library's BMI and its
  `std.cc.obj`.
- `ar t` of `probe_core.lib`: `core_impl.cpp.obj`, `std.cc.obj`, `core.cppm.obj`.
- The consumer link line still names `...\probe_core\...\std.cc.obj` directly and links
  `-Lbuild\...\debug -lprobe_core`. This is Xmake-generated; nothing to add manually.
- Incremental rebuild is real: with nothing changed Xmake prints no actions and
  `[100%]: build ok, spent 0.125s`. Editing only `core_impl.cpp` (version 1→2) rebuilt the
  implementation, archive and links; both apps printed the new value. Editing the interface
  (adding a field to `Item`) rebuilt `probe.core` and both consumer TUs, the implementation,
  the archive and both links, spent 0.484 s.
- Mode switch rebuilds module artifacts: configure release explicitly → 9.4 s clean build
  (`std.gcm` 32,723,312 B); configure debug explicitly → 9.3 s; release again → 8.2 s.
  Separate per-mode directories exist under `build\.gens\<target>\windows\x64\<mode>\...`;
  the mode switch is expensive mostly because std is rebuilt and reused only within a mode.
  These wall times include configuring/scanning and are machine-specific.

## 3. Named partitions, facades, scanner/mapper

All three shapes pass with default policies (`build.c++.modules.reuse=true`), as long as
export rules are followed:

| Probe | Shape | Result |
| --- | --- | --- |
| `03-partitions-single-target` | `probe.core:types` + `probe.core:ops` + primary `probe.core` + `main.cpp` in one target | `item=21 doubled=42 version=1`, 8.2 s |
| `04-partition-across-targets` | same library as static `probe_core`; `app_a` and `app_b` `add_deps("probe_core")` and `import probe.core` | both apps pass, 7.3 s; only `probe_core` has `.gcm` files |
| `08-facade-reexport` | top-level `probe.types`, `probe.ops` (`import probe.types`), facade `probe.facade` with `export import probe.types; export import probe.ops;`; app imports only `probe.facade` | `item=21 doubled=42`, 7.0 s |

Concrete files that work:

```cpp
// src/core/types.cppm
export module probe.core:types;
export namespace probe {
struct Item { int value; };
}

// src/core/ops.cppm
export module probe.core:ops;
import :types;
export namespace probe {
auto doubled(const Item& item) -> int { return item.value * 2; }
}

// src/core/core.cppm
export module probe.core;
export import :types;
export import :ops;
// app main.cpp: import probe.core;  then use probe::Item / probe::doubled
```

**The one trap that cost us several false failures: mark declarations exported.** In the
first versions `types.cppm` had `namespace probe { struct Item ... }` without `export`.
Re-exporting the partition (`export import :types;`) does **not** export names the partition
did not export. Downstream TUs then fail with
`error: 'Item' is not a type name in namespace 'probe'`. This looks like a broken mapper but
is standard module visibility. After adding `export namespace probe` (and rebuilding clean)
03/04/08 all passed. Keep `export` on every namespace/declaration meant for importers,
including inside partition interface units.

Default-reuse detail from the passing `04`: building `app_a`/`app_b` did **not** create BMIs
under their `.gens`; the library's `.gens\probe_core\...` holds `probe.core.gcm`,
`probe.core_PARTITION_ops.gcm`, `probe.core_PARTITION_types.gcm` and `std.gcm`. Xmake
generates one temporary mapper per compiling TU, under
`%TEMP%\.xmake\<yymmdd>\<hash>\<file>.mapper.txt`, starting with `root <projectdir>` and
then `<logical-name> <absolute-bmi>` lines. For example the library's `core.cppm` mapper
contained `probe.core`, `probe.core:ops`, `probe.core:types`; a consumer `main.cpp` mapper
contains `probe.core` pointing at the library's BMI. Mappers are regenerated and are not
project files. Compilation order is handled by Xmake's dependency graph; we did not test
cyclic partitions (a cycle is invalid C++ module design anyway).

**Partition implementation units are the real Xmake limitation found.** With
`ops.cppm` declaring `auto doubled(const Item& item) -> int;` and an `ops_impl.cpp` containing
`module probe.core:ops; ... auto doubled(...) { ... }`, Xmake 3.1.1 fails the whole build
before compiling:

```
error: duplicate module name detected for "probe.core:ops"
  <probe_core> -> src\core\ops.cppm
  <probe_core> -> src\core\ops_impl.cpp
```

The P1689 scan reports the interface unit with `is-interface: true` and the implementation
unit with `is-interface: false`; Xmake's `_parse_moduleinfo`/`_get_edges`
(`rules\c++\modules\scanner.lua`) treats both as providers and reports the duplicate. Probe
`04b-partition-impl-unit` reproduces it with the default policies.

Recommendation for the milestone: put partition definitions **inline in the partition
interface `.cppm`** (as 03/04/08 do), or declare in the primary interface and define in the
primary implementation unit (proven for a primary module). Do not create `.cpp` partition
implementation units under this Xmake version.

## 4. `import std;`, the manifest, cost and policies

### Manifest path is a quoting artifact

- Plain PowerShell invocation `& $g++ -print-file-name=libstdc++.modules.json` printed
  `libstdc++`.
- Quoting the argument (`& $g++ '-print-file-name=libstdc++.modules.json'`), `cmd /c`, and
  Xmake's `os.iorunv` all return
  `D:/Applications/env/mingw64/bin/../lib/gcc/x86_64-w64-mingw32/16/../../../../lib/libstdc++.modules.json`,
  i.e. `D:\Applications\env\mingw64\lib\libstdc++.modules.json`.
- Xmake auto-detects it. **No workaround is needed.** The manifest names `std` and
  `std.compat` with source paths resolving to
  `D:\Applications\env\mingw64\include\c++\16\bits\std.cc` and `...\bits\std.compat.cc`.

### What the default policy builds and costs

Policy `build.c++.modules.std` defaults to true (`core\project\policy.lua`). For a module
target Xmake adds std + std.compat sources and compiles what the graph needs. In debug:

| Probe | What it uses | Wall time (clean debug) | GCM artifacts |
| --- | --- | --- | --- |
| `01-basic` | one module, **no** `import std;` | 8.3 s | `probe.greeter.gcm` 1,456 B + `std.gcm` 33,137,648 B (std is compiled anyway; std.compat was scanned/culled) |
| `05-std-import` | module + main both `import std;` | 11 s | `probe.stdlib.gcm` 2,288 B + `std.gcm` 33,137,664 B; no `std.compat.gcm` |
| `06-std-compat` | `import std.compat;` in a `.cpp` (see policy note below) | 9.8 s | `std.gcm` 33,137,648 B + `std.compat.gcm` 285,520 B |
| `02-library` | module static lib, two consumers | 9.1 s debug, 9.4 s release | one `std.gcm` per module-owning target/mode (debug 33,137,648 B; release 32,723,312 B) |

`std.gcm` lives at
`build\.gens\<target>\windows\x64\<mode>\rules\bmi\cache\interfaces\<hash>\std.gcm`
(hash `7dca8613172a543c` in these debug builds). With default reuse, consumers in 02/04/09
share the library target's `std.gcm`; only `probe_core` (or `probe_cli_support`) has one.
Turning reuse off (`set_policy("build.c++.modules.reuse", false)`) made every consumer
compile its own ~33 MB `std.gcm` under its own `.gens` (observed during the 04
investigation), so leave reuse on. Mode switches rebuild per mode.

### Turning std off, and `std.compat`

- Policy off in `xmake.lua`: `set_policy("build.c++.modules.std", false)`.
- Policy off on the command line uses colon syntax:
  `xmake f -P . -c -y -m debug --toolchain=mingw --sdk=... --policies=build.c++.modules.std:n`.
  The form `--policies=build.c++.modules.std=false` prints
  `warning: unknown policy(build.c++.modules.std=false)` and leaves std enabled.
- With std off, `01-basic` (which does not import std) built in **2.21 s** and produced only
  `probe.greeter.gcm` (1,456 B) — i.e. std cost ≈ 6 s and ~33 MB here.
- With std off, `05-std-import` fails deterministically:
  `error: <std_app> missing std dependency for module src\main.cpp` (exit -1). So disabling
  the policy is only an option for code that uses standard headers instead of `import std;`.
- `std.compat` works. Probe 06's `xmake.lua` also has
  `set_policy("build.c++.modules", true)` because the target has only a `.cpp`; with that it
  printed `compat_app: size=3 first=1` (unqualified `printf`, `std::vector`). Its extra BMI
  is small (285,520 B) and it reuses the same `std.gcm`. It is **not needed for ordinary
  `std::` usage** (05 imports only `std`); choose it only if code needs the global C names.
  We recommend plain `import std;` plus explicit headers such as `<cstdio>` where C names are
  wanted.

## 5. Doctest 2.4.12 next to modules

Probe `07-doctest` copies the project's custom `package("doctest")` (2.4.12, same URL/hash);
the already-installed package was reused without a download. The project module
`probe.math` imports std; test targets use `add_deps("probe_math")`, `add_packages("doctest")`
and `add_defines("DOCTEST_CONFIG_USE_STD_HEADERS")`. `tests_common/main.cpp` is exactly the
project's existing pattern and needs no change:

```cpp
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN

#include <doctest.h>
```

### Include order: doctest header first, modules after

- `#include <doctest.h>` → `import std; import probe.math;` **compiles**. With the linker
  workaround below it runs and its `CHECK`/`CHECK_EQ` pass (1 test / 2 assertions).
- `#include <doctest.h>` → `import probe.math;` (only the project module) also compiles and
  passes (1 test / 1 assertion) — the module's own `import std` is fine.
- The reverse order, `import probe.math;` → `#include <doctest.h>`, **fails to compile**
  with a flood of std re-declaration errors (e.g. `cstddef:77 conflicting declaration of
  template ... std::__byte_operand`). Keep `#include <doctest.h>` (and Windows/std headers)
  before all module imports in every test TU.
- Removing `DOCTEST_CONFIG_USE_STD_HEADERS` did not change any of the above: including
  doctest.h still pulls `<exception>`, `<stdexcept>`, `<string>` (doctest.h lines ~3185–3191)
  and the same failure appears. Keep the project's define if it already works for other
  reasons; it is not the cause.
- Macros and static test registration work: each passing variant printed the doctest
  summary and executed the cases (`test cases: 1 | 1 passed`, etc.). No change to either
  `main.cpp` is otherwise needed.

### The C++26 link failure (independent of modules)

With the above include order and `-std=c++26`, compilation succeeds but **every test binary
fails at link**:

```
ld.exe: ...\libstdc++.a(cow-stdexcept.o):cow-stdexcept.cc:(.text$_ZNSt11logic_errorC2ERKS_+0x0):
  multiple definition of `std::logic_error::logic_error(std::logic_error const&)';
  build\.objs\t_include_project\...\tests_common\main.cpp.obj:
  D:/Applications/env/mingw64/include/c++/16/bits/stdexcept_except.h:273: first defined here
```

This is not caused by the module rule. A plain header-only doctest test compiled directly
with `g++ -std=c++26 -DDOCTEST_CONFIG_USE_STD_HEADERS -I <doctest include> dt.cpp` fails the
same way. GCC 16.2's libstdc++ in C++26 mode defines `std::logic_error` members `constexpr`
inline (`__cpp_lib_constexpr_exceptions >= 202502L`, header line 262 onward); doctest's
`throw_exception(std::logic_error(...))` causes the linker to pull `cow-stdexcept.o` from the
static `libstdc++.a`, whose out-of-line copy constructor is then a duplicate. C++23 does not
enter that header branch.

Workarounds actually tested:

| Workaround | Result | Notes |
| --- | --- | --- |
| `add_ldflags("-Wl,--allow-multiple-definition")` on doctest test targets | **works with modules + `import std;`**; all three include-first variants link, run and pass | Minimal project-local change; relaxes duplicate-definition diagnosis for that binary. Use on unit and e2e test targets. |
| Compile the doctest TU(s) with `-std=c++23` instead of c++26 | plain doctest TU links and passes | **Not tested** with module imports/BMI reuse; lowering the whole project's standard would also conflict with the milestone's C++26 goal. Candidate only. |
| Link against the distro's shared libstdc++: add `-L D:\Applications\env\mingw64\lib\shared-unstable\lib -lstdc++` | plain doctest TU links and passes with `lib\shared-unstable\bin` on `PATH` | Import lib is `lib\shared-unstable\lib\libstdc++.dll.a`, DLL in `lib\shared-unstable\bin`. Not tested in Xmake/module builds; more environment coupling. |
| `-D_GLIBCXX_USE_CXX11_ABI=0` | still fails | Not a workaround. |

Probe `09-cli-layout` also builds with `add_ldflags("-Wl,--allow-multiple-definition")` and
its e2e doctest binary links, launches the exe and passes 2 test cases / 3 assertions.

**Impact for the milestone:** the existing test targets (`set_languages("cxx26")`, doctest) on
this exact MinGW would hit the same link error even without modules, so add the linker flag
(or otherwise address this) in the test targets during the migration. Re-run a clean build;
incremental links of already-good binaries hid nothing in our probes.

## 6. CLI layout: one support library, thin main, e2e that launches the exe

Probe `09-cli-layout` verified the shape:

```lua
target("probe_cli_support")
    set_kind("static")
    add_files("src/cli_support/*.cppm", {public = true})

target("probe_cli")
    set_kind("binary")
    add_deps("probe_cli_support")
    add_files("src/cli/main.cpp")          -- only main.cpp: import probe.cli.args; ...
    set_rundir("$(projectdir)")

target("probe_cli_e2e")
    set_kind("binary")
    add_deps("probe_cli", "probe_cli_support")   -- builds the exe into the same dir, links support
    add_files("tests/e2e/*.cpp")
    add_packages("doctest")
    add_defines("DOCTEST_CONFIG_USE_STD_HEADERS")
    add_ldflags("-Wl,--allow-multiple-definition")
    set_group("tests/e2e")
    set_rundir("$(projectdir)")
```

- The support module (`probe.cli.args`, `import std;`) is owned by the static library;
  `probe_cli`'s `main.cpp` only imports it and forwards `argc/argv`.
- The e2e binary links the same support library and calls `probe::cli::run(...)` directly
  (so it no longer recompiles CLI `.cpp`). It also launches the real executable.
- Repo helper fact: `tests/e2e/cli/_test_cli_helpers.hpp` resolves `clubmoss.exe` as
  `parent_path(GetModuleFileNameW(nullptr)) / "clubmoss.exe"`. So the executable must be
  produced by `add_deps("clubmoss", ...)` in the same output directory as the e2e test. The
  probe copied that resolution logic and found `probe_cli.exe`; both tests passed
  (`test cases: 2 | 2 passed`, `assertions: 3 | 3 passed`).
- GCM directories exist only under `build\.gens\probe_cli_support\...`: `probe.cli.args.gcm`
  (76,160 B) and `std.gcm` (33,137,664 B). Neither `probe_cli` nor `probe_cli_e2e` has its
  own BMIs — both reuse the support library's. Clean debug build 14.9 s including doctest
  package setup.
- Suggested real-target adaptation: split today's `clubmoss` sources into
  `clubmoss_cli_support` (all CLI modules and non-main translation units, kept out of the
  `main.cpp`) and a thin `clubmoss` (`src/cli/main.cpp` only, or main plus nothing else).
  `e2e_tests_cli` drops `src/cli/io/toml.cpp` / `src/cli/io/decoders.cpp` and links
  `clubmoss_cli_support` (keep `add_deps("clubmoss", "clubmoss_cli_support")`; keep
  `set_rundir("$(projectdir)")`). `unit_tests_core` and `clubmoss_core` stay as module
  libraries with `{public = true}` `.cppm` files.
- `benchmarks/m0/xmake.lua`'s `m0_stage_probe` currently `add_files` five CLI `.cpp` and
  `add_includedirs("../../src")`; in the modular layout it should instead
  `add_deps("clubmoss_cli_support")` and its `probe.cpp` should `import` the CLI modules
  instead of `#include "cli/..."`. This m0 part was **not probed** (only the layout was);
  it follows the same support-library pattern.

## 7. Other build / cleanup pitfalls and recommendations

- **Explicit `add_files` is required** for `.cppm` (globs included). Recognized module
  extensions: `.cppm .ccm .cxxm .c++m .mpp .mxx .ixx`. Use `.cppm` + `.cpp`.
- **Cache locations observed**:
  - BMI interfaces: `build\.gens\<target>\windows\x64\<mode>\rules\bmi\cache\interfaces\<hash>\<module>.gcm`
    (partition file: `probe.core_PARTITION_types.gcm`), plus `...\bmi\cache\scans\<hash>\<file>.json`
    (P1689 JSON) and `.i`/`.d` files.
  - Project-local module metadata: `.xmake\windows\x64\cache\cxxmodules`.
  - Temporary per-TU compiler mappers: `%TEMP%\.xmake\<yymmdd>\<hash>\<source>.mapper.txt`.
  - Std BMI and std object are ordinary members of these dirs; the module static archive
    contains `std.cc.obj` as observed.
- **Cleaning:** `xmake clean -P .` removes compiled artifacts but keeps `.xmake` config
  (rebuild worked without reconfiguring). `xmake clean -a -P .` removes `.xmake` entirely
  (config lost) while `build\` can remain; a following bare `xmake` on this machine defaults
  to MSVC release. After `clean -a` always re-run the full configure command with
  `--toolchain=mingw --sdk=...`.
- **Debug ↔ release** reconfigures rebuild all module/std artifacts for the new mode (each
  mode has its own `.gens` tree). Budget ~8–10 s clean per mode for these small probes.
- **Parallel build:** default `build.jobgraph` is true and module compiles are scheduled by
  the module DAG; observed std→project modules in dependency order. `config.lua` sets a
  target fence only when `build.jobgraph=false` (cross-target parallel disabled). We did
  not benchmark parallel scaling; no parallel-build failure was observed in the passing
  probes.
- **Warning flags:** no module-specific warnings appeared in probe builds. Xmake maps
  `set_warnings("all")` to `-Wall` for GCC (`modules\core\tools\gcc.lua`, lines ~489–496;
  `allextra` is `-Wall -Wextra`). The existing `m0_stage_probe` uses `set_warnings("all")`;
  we did not rebuild it here.
- **`compile_commands.json`:** in probe 09, `xmake project -P . -k compile_commands` wrote
  `compile_commands.json` with 5 entries (std.cc, the `.cppm`, both test TUs and main.cpp).
  Entries have `directory`, `arguments`, `file`. Module entries contain
  `-fmodule-mapper=<%TEMP%\.xmake\...\hash>\<file>.mapper.txt>` and `-x c++ -fmodules`, i.e.
  they point at ephemeral mapper files; regenerate before relying on them in tools. The
  generated file was removed after inspection.
- Do not commit nested probe build artifacts: the worktree root `.gitignore` only ignores
  root-anchored `/build/` and `/.xmake/`; each probe dir has its own `.gitignore` and the
  probe tree is committed source-only.

## Probe index (`research/probes/xmake-toolchain/`)

| Probe | Purpose | Status |
| --- | --- | --- |
| `01-basic` | single binary; interface + primary impl unit; `import probe.greeter` | pass |
| `02-library` | static module library (`{public=true}`), two consumers, incremental, mode switch | pass |
| `03-partitions-single-target` | named partitions + primary + main in one target | pass (after `export` fix) |
| `04-partition-across-targets` | partitions re-exported from a static lib to two app targets, default reuse | pass |
| `04b-partition-impl-unit` | partition `.cpp` implementation unit | **fails** (duplicate module name) |
| `05-std-import` | `import std;` in module and main | pass |
| `06-std-compat` | `import std.compat;` in a `.cpp`-only target with `build.c++.modules=true` | pass |
| `07-doctest` | doctest + modules, include-order and cxx26 link workarounds; four variants | three pass with linker flag; import-before-include variant fails to compile |
| `08-facade-reexport` | top-level modules + re-export facade across target boundary | pass |
| `09-cli-layout` | support static lib + thin CLI main + e2e doctest linked to support and spawning exe | pass |

### Not probed / remaining uncertainty

- Cyclic module partitions/imports (invalid by design; not attempted).
- Doctest with a c++23 module build or with the shared-libstdc++ workaround under Xmake.
- Parallel build timing/scaling beyond the default jobgraph runs.
- `m0_stage_probe` conversion (layout advised above, not compiled).
- Whether an official Xmake release after 3.1.1 fixes partition implementation units; the
  installed 3.1.1 behavior is the recorded blocker.
