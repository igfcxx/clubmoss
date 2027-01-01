# GCC 16.2 module-language probes

These are the committed, minimal reproductions for ticket 02. The full
discussion and standard references are in
[`../../research/02-gcc-module-semantics.md`](../../research/02-gcc-module-semantics.md).

From the `research-semantics` worktree, with MinGW GCC 16.2 on `PATH`:

```powershell
pwsh -File .scratch/cpp-modules-milestone/probes/02-gcc-module-semantics/run-probes.ps1
```

The script builds a fresh `std.gcm` when one is not already in
`build/research-semantics/std-build/gcm.cache`, copies this directory to an
ignored timestamped `build/research-semantics/probes-02/run-*` directory, and
runs each group there. It records complete compiler output next to the copied
sources and prints only PASS/FAIL lines and a summary. Compile-only negative
probes are expected to fail; successful positive probes are linked and run.

The `windows` and `doctest` groups require the actual headers from this
machine's MinGW and doctest installations. Override `-IncludeDir` for the
doctest group when necessary.

The direct probes are intentionally separate from Xmake and production
sources. The `-O2` on the include-first doctest link avoids an unrelated
GCC 16.2 MinGW libstdc++ C++26 duplicate `logic_error` copy-constructor
symbol; see the findings for the `-O0` evidence.
