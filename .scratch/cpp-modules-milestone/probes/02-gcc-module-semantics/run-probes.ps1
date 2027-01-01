[CmdletBinding()]
param(
    [string]$Compiler = 'D:\Applications\env\mingw64\bin\g++.exe',
    [string]$IncludeDir = 'C:\Users\sun\AppData\Local\.xmake\packages\d\doctest\2.4.12\96a7b7062b77491d833801df31cee76c\include',
    [string]$StdGcm = ''
)

$ErrorActionPreference = 'Stop'
$worktree = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..\..'))
$buildRoot = Join-Path $worktree 'build\research-semantics'

if (-not (Test-Path -LiteralPath $Compiler)) {
    throw "Compiler not found: $Compiler"
}
if (-not (Test-Path -LiteralPath (Join-Path $IncludeDir 'doctest.h'))) {
    throw "doctest.h not found under IncludeDir: $IncludeDir"
}

if (-not $StdGcm) {
    $StdGcm = Join-Path $buildRoot 'std-build\gcm.cache\std.gcm'
}
if (-not (Test-Path -LiteralPath $StdGcm)) {
    $stdBuild = Join-Path $buildRoot 'std-build'
    $stdCache = Join-Path $stdBuild 'gcm.cache'
    New-Item -ItemType Directory -Force -Path $stdCache | Out-Null

    $version = (& $Compiler -dumpfullversion 2>$null).Trim()
    $major = ($version -split '\.')[0]
    $prefix = Split-Path (Split-Path $Compiler -Parent) -Parent
    $stdSource = Join-Path $prefix "include\c++\$major\bits\std.cc"
    if (-not (Test-Path -LiteralPath $stdSource)) {
        $stdSource = Get-ChildItem -LiteralPath (Join-Path $prefix 'include\c++') -Directory |
            ForEach-Object { Join-Path $_.FullName 'bits\std.cc' } |
            Where-Object { Test-Path -LiteralPath $_ } |
            Select-Object -First 1
    }
    if (-not $stdSource) {
        throw "Could not locate bits/std.cc below $prefix; pass -StdGcm explicitly."
    }

    Write-Host "Building the GCC std module once in $stdBuild"
    Push-Location -LiteralPath $stdBuild
    try {
        $stdOutput = & $Compiler -std=c++26 -fmodules -c $stdSource -o std.o 2>&1 |
            ForEach-Object { $_.ToString() }
        $stdExit = $LASTEXITCODE
    } finally {
        Pop-Location
    }
    if ($stdExit -ne 0) {
        $stdOutput | Write-Host
        throw "Building std.gcm failed with exit $stdExit"
    }
    if (-not (Test-Path -LiteralPath $StdGcm)) {
        throw "std module build did not produce $StdGcm"
    }
}

$runRoot = Join-Path $buildRoot 'probes-02'
$runDir = Join-Path $runRoot ('run-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
New-Item -ItemType Directory -Force -Path $runDir | Out-Null

Get-ChildItem -LiteralPath $PSScriptRoot -Directory | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination $runDir -Recurse
}
Get-ChildItem -LiteralPath $runDir -Directory | ForEach-Object {
    $cache = Join-Path $_.FullName 'gcm.cache'
    New-Item -ItemType Directory -Force -Path $cache | Out-Null
    Copy-Item -LiteralPath $StdGcm -Destination (Join-Path $cache 'std.gcm')
}

$script:ProbeState = @{
    Compiler = $Compiler
    RunDir = $runDir
    IncludeDir = $IncludeDir
    Total = 0
    Failed = [System.Collections.Generic.List[string]]::new()
}

function Invoke-CompilerProbe {
    param(
        [Parameter(Mandatory)][string]$Scenario,
        [Parameter(Mandatory)][string]$Label,
        [Parameter(Mandatory)][string[]]$Arguments,
        [switch]$ExpectedFail
    )

    $state = $script:ProbeState
    $dir = Join-Path $state.RunDir $Scenario
    $all = @('-std=c++26', '-fmodules') + $Arguments
    Push-Location -LiteralPath $dir
    try {
        $lines = & $state.Compiler @all 2>&1 | ForEach-Object { $_.ToString() }
        $exit = $LASTEXITCODE
    } finally {
        Pop-Location
    }

    $log = Join-Path $dir "$Label.log"
    Set-Content -LiteralPath $log -Encoding utf8 -Value @(
        "cwd: $dir"
        "command: $($state.Compiler) $($all -join ' ')"
        "exit: $exit"
        ''
        $lines
    )

    $ok = if ($ExpectedFail) { $exit -ne 0 } else { $exit -eq 0 }
    $state.Total += 1
    if ($ok) {
        Write-Host ("PASS {0}/{1} (exit {2}{3})" -f $Scenario, $Label, $exit, $(if ($ExpectedFail) { ', expected failure' } else { '' }))
    } else {
        $state.Failed.Add("$Scenario/$Label")
        Write-Host ("FAIL {0}/{1} (exit {2}) - see {3}" -f $Scenario, $Label, $exit, $log)
    }
}

function Invoke-ProgramProbe {
    param(
        [Parameter(Mandatory)][string]$Scenario,
        [Parameter(Mandatory)][string]$Label,
        [Parameter(Mandatory)][string]$Executable
    )

    $state = $script:ProbeState
    $dir = Join-Path $state.RunDir $Scenario
    $path = Join-Path $dir $Executable
    Push-Location -LiteralPath $dir
    try {
        $lines = & $path 2>&1 | ForEach-Object { $_.ToString() }
        $exit = $LASTEXITCODE
    } finally {
        Pop-Location
    }

    $log = Join-Path $dir "$Label.log"
    Set-Content -LiteralPath $log -Encoding utf8 -Value @("cwd: $dir", "program: $path", "exit: $exit", '', $lines)

    $state.Total += 1
    if ($exit -eq 0) {
        Write-Host ("PASS {0}/{1} (exit {2})" -f $Scenario, $Label, $exit)
    } else {
        $state.Failed.Add("$Scenario/$Label")
        Write-Host ("FAIL {0}/{1} (exit {2}) - see {3}" -f $Scenario, $Label, $exit, $log)
    }
}

# Named module partitions are imported by a facade, never by an outside name.
Invoke-CompilerProbe partitions types -Arguments @('-c', 'types.cppm', '-o', 'types.obj')
Invoke-CompilerProbe partitions facade -Arguments @('-c', 'facade.cppm', '-o', 'facade.obj')
Invoke-CompilerProbe partitions link -Arguments @('main.cpp', 'facade.obj', 'types.obj', '-o', 'main.exe')
Invoke-ProgramProbe partitions run -Executable 'main.exe'
Invoke-CompilerProbe partitions external-partition-rejected -ExpectedFail -Arguments @('-c', 'bad-external-partition.cpp', '-o', 'bad-external-partition.obj')

# A non-exported import makes std declarations reachable, but names are not visible.
Invoke-CompilerProbe reachability interface -Arguments @('-c', 'stdexp.cppm', '-o', 'stdexp.obj')
Invoke-CompilerProbe reachability use-auto -Arguments @('use_auto.cpp', 'stdexp.obj', '-o', 'use_auto.exe')
Invoke-ProgramProbe reachability run-auto -Executable 'use_auto.exe'
Invoke-CompilerProbe reachability explicit-name-rejected -ExpectedFail -Arguments @('-c', 'use_explicit_without_std.cpp', '-o', 'use_explicit_without_std.obj')
Invoke-CompilerProbe reachability reexport-interface -Arguments @('-c', 'exported.cppm', '-o', 'exported.obj')
Invoke-CompilerProbe reachability reexport-link -Arguments @('use_exported.cpp', 'exported.obj', '-o', 'use_exported.exe')
Invoke-ProgramProbe reachability reexport-run -Executable 'use_exported.exe'

# Defaulted comparisons over std library members in an imported class.
Invoke-CompilerProbe comparisons beans -Arguments @('-c', 'beans.cppm', '-o', 'beans.obj')
Invoke-CompilerProbe comparisons helpers -Arguments @('-c', 'helpers.cppm', '-o', 'helpers.obj')
Invoke-CompilerProbe comparisons primitive -Arguments @('use_primitive.cpp', 'beans.obj', '-o', 'use_primitive.exe')
Invoke-ProgramProbe comparisons run-primitive -Executable 'use_primitive.exe'
Invoke-CompilerProbe comparisons string -Arguments @('use_string.cpp', 'beans.obj', '-o', 'use_string.exe')
Invoke-ProgramProbe comparisons run-string -Executable 'use_string.exe'
Invoke-CompilerProbe comparisons array-without-std-rejected -ExpectedFail -Arguments @('-c', 'use_array_without_std.cpp', '-o', 'use_array_without_std.obj')
Invoke-CompilerProbe comparisons optional-without-std-rejected -ExpectedFail -Arguments @('-c', 'use_optional_without_std.cpp', '-o', 'use_optional_without_std.obj')
Invoke-CompilerProbe comparisons spaceship-without-std-rejected -ExpectedFail -Arguments @('-c', 'use_layout_without_std.cpp', '-o', 'use_layout_without_std.obj')
Invoke-CompilerProbe comparisons array-with-std -Arguments @('use_with_std.cpp', 'beans.obj', '-o', 'use_with_std.exe')
Invoke-ProgramProbe comparisons run-with-std -Executable 'use_with_std.exe'
Invoke-CompilerProbe comparisons explicit-operator -Arguments @('use_explicit.cpp', 'beans.obj', '-o', 'use_explicit.exe')
Invoke-ProgramProbe comparisons run-explicit -Executable 'use_explicit.exe'
Invoke-CompilerProbe comparisons provider-helper -Arguments @('use_helper.cpp', 'helpers.obj', '-o', 'use_helper.exe')
Invoke-ProgramProbe comparisons run-helper -Executable 'use_helper.exe'

# Templates, aliases, enums, inline constants and arrays across two importers.
Invoke-CompilerProbe values interface -Arguments @('-c', 'values.cppm', '-o', 'values.obj')
Invoke-CompilerProbe values importer-one -Arguments @('-c', 'one.cpp', '-o', 'one.obj')
Invoke-CompilerProbe values importer-two -Arguments @('-c', 'two.cpp', '-o', 'two.obj')
Invoke-CompilerProbe values link -Arguments @('main.cpp', 'values.obj', 'one.obj', 'two.obj', '-o', 'main.exe')
Invoke-ProgramProbe values run -Executable 'main.exe'

# Known MinGW defect: a non-template inline function's local static is strong.
Invoke-CompilerProbe inline-local interface -Arguments @('-c', 'counter.cppm', '-o', 'counter.obj')
Invoke-CompilerProbe inline-local importer-one -Arguments @('-c', 'one.cpp', '-o', 'one.obj')
Invoke-CompilerProbe inline-local importer-two -Arguments @('-c', 'two.cpp', '-o', 'two.obj')
Invoke-CompilerProbe inline-local link-expected-multiple-definition -ExpectedFail -Arguments @('main.cpp', 'one.obj', 'two.obj', 'counter.obj', '-o', 'main.exe')

# The corresponding template's function-local static does merge in GCC 16.2.
Invoke-CompilerProbe inline-local-template interface -Arguments @('-c', 'counter.cppm', '-o', 'counter.obj')
Invoke-CompilerProbe inline-local-template importer-one -Arguments @('-c', 'one.cpp', '-o', 'one.obj')
Invoke-CompilerProbe inline-local-template importer-two -Arguments @('-c', 'two.cpp', '-o', 'two.obj')
Invoke-CompilerProbe inline-local-template link -Arguments @('main.cpp', 'one.obj', 'two.obj', 'counter.obj', '-o', 'main.exe')
Invoke-ProgramProbe inline-local-template run -Executable 'main.exe'

# Interface, primary implementation, implementation partitions and their helpers.
Invoke-CompilerProbe implementation interface -Arguments @('-c', 'ids.cppm', '-o', 'ids.obj')
Invoke-CompilerProbe implementation implementation-unit -Arguments @('-c', 'ids_impl.cpp', '-o', 'ids_impl.obj')
Invoke-CompilerProbe implementation link -Arguments @('main.cpp', 'ids.obj', 'ids_impl.obj', '-o', 'main.exe')
Invoke-ProgramProbe implementation run -Executable 'main.exe'
Invoke-CompilerProbe implementation missing-interface-declaration-rejected -ExpectedFail -Arguments @('-c', 'bad-undeclared.cppm', '-o', 'bad-undeclared.obj')
Invoke-CompilerProbe implementation anonymous-exposure-rejected -ExpectedFail -Arguments @('-c', 'bad-anonymous-exposure.cppm', '-o', 'bad-anonymous-exposure.obj')

# std::bit_cast is usable in exported inline/template bodies, including constant evaluation.
Invoke-CompilerProbe bitcast interface -Arguments @('-c', 'bitcast.cppm', '-o', 'bitcast.obj')
Invoke-CompilerProbe bitcast link -Arguments @('main.cpp', 'bitcast.obj', '-o', 'main.exe')
Invoke-ProgramProbe bitcast run -Executable 'main.exe'

Invoke-CompilerProbe module-layout detail-partition -Arguments @('-c', 'core_detail.cppm', '-o', 'core_detail.obj')
Invoke-CompilerProbe module-layout api-partition -Arguments @('-c', 'core_api.cppm', '-o', 'core_api.obj')
Invoke-CompilerProbe module-layout api-implementation-partition -Arguments @('-c', 'core_apiimpl.cppm', '-o', 'core_apiimpl.obj')
Invoke-CompilerProbe module-layout primary-interface -Arguments @('-c', 'core.cppm', '-o', 'core.obj')
Invoke-CompilerProbe module-layout primary-implementation-unit -Arguments @('-c', 'core.cpp', '-o', 'core_impl.obj')
Invoke-CompilerProbe module-layout link -Arguments @('main.cpp', 'core.obj', 'core_impl.obj', 'core_api.obj', 'core_apiimpl.obj', 'core_detail.obj', '-o', 'main.exe')
Invoke-ProgramProbe module-layout run -Executable 'main.exe'

# GCC's manual lists partition visibility as a known missing rule.
Invoke-CompilerProbe partition-visibility detail -Arguments @('-c', 'detail.cppm', '-o', 'detail.obj')
Invoke-CompilerProbe partition-visibility exported-inline -Arguments @('-c', 'leak.cppm', '-o', 'leak.obj')
Invoke-CompilerProbe partition-visibility link -Arguments @('main.cpp', 'leak.obj', 'detail.obj', '-o', 'main.exe')
Invoke-ProgramProbe partition-visibility run -Executable 'main.exe'

# A cyclic interface dependency has no gcm to load yet.
Invoke-CompilerProbe cycles first-interface-rejected -ExpectedFail -Arguments @('-c', 'a.cppm', '-o', 'a.obj')

# A duplicate forward declaration in another module is a distinct class.
Invoke-CompilerProbe forward defining-module -Arguments @('-c', 'a.cppm', '-o', 'a.obj')
Invoke-CompilerProbe forward separate-forward-interface -Arguments @('-c', 'b_fwd.cppm', '-o', 'b_fwd_iface.obj')
Invoke-CompilerProbe forward separate-forward-impl -Arguments @('-c', 'b_fwd.cpp', '-o', 'b_fwd_impl.obj')
Invoke-CompilerProbe forward ambiguous-name-rejected -ExpectedFail -Arguments @('-c', 'use_ambiguous.cpp', '-o', 'use_ambiguous.obj')
Invoke-CompilerProbe forward importing-interface -Arguments @('-c', 'b_import.cppm', '-o', 'b_import_iface.obj')
Invoke-CompilerProbe forward importing-impl -Arguments @('-c', 'b_import.cpp', '-o', 'b_import_impl.obj')
Invoke-CompilerProbe forward auto-link -Arguments @('use_auto.cpp', 'a.obj', 'b_import_iface.obj', 'b_import_impl.obj', '-o', 'use_auto.exe')
Invoke-ProgramProbe forward run-auto -Executable 'use_auto.exe'
Invoke-CompilerProbe forward name-only-rejected -ExpectedFail -Arguments @('-c', 'use_name_only.cpp', '-o', 'use_name_only.obj')
Invoke-CompilerProbe forward both-imports-link -Arguments @('use_name_both.cpp', 'a.obj', 'b_import_iface.obj', 'b_import_impl.obj', '-o', 'use_name_both.exe')
Invoke-ProgramProbe forward run-both-imports -Executable 'use_name_both.exe'

# Old headers in the GMF stay in the global module; purview headers attach to M.
Invoke-CompilerProbe legacy bridge-interface -Arguments @('-c', 'bridge.cppm', '-o', 'bridge.obj')
Invoke-CompilerProbe legacy bridge-with-header -Arguments @('both.cpp', 'bridge.obj', '-o', 'both.exe')
Invoke-ProgramProbe legacy run-bridge-with-header -Executable 'both.exe'
Invoke-CompilerProbe legacy bridge-auto-only -Arguments @('auto_only.cpp', 'bridge.obj', '-o', 'auto_only.exe')
Invoke-ProgramProbe legacy run-bridge-auto-only -Executable 'auto_only.exe'
Invoke-CompilerProbe legacy name-without-header-rejected -ExpectedFail -Arguments @('-c', 'use_name_without_header.cpp', '-o', 'use_name_without_header.obj')
Invoke-CompilerProbe legacy purview-interface -Arguments @('-c', 'bridge_purview.cppm', '-o', 'bridge_purview.obj')
Invoke-CompilerProbe legacy purview-implementation -Arguments @('-c', 'bridge_purview.cpp', '-o', 'bridge_purview_impl.obj')
Invoke-CompilerProbe legacy global-type-passed-to-purview-rejected -ExpectedFail -Arguments @('-c', 'use_purview.cpp', '-o', 'use_purview.obj')
Invoke-CompilerProbe legacy std-header-in-purview-rejected -ExpectedFail -Arguments @('-c', 'bridge_purview_std.cppm', '-o', 'bridge_purview_std.obj')

# windows.h works in the GMF; macros never cross an import.
Invoke-CompilerProbe windows gmf-interface -Arguments @('-c', 'winapi.cppm', '-o', 'winapi.obj')
Invoke-CompilerProbe windows use-without-header -Arguments @('use_without_header.cpp', 'winapi.obj', '-o', 'use_without_header.exe')
Invoke-ProgramProbe windows run-without-header -Executable 'use_without_header.exe'
Invoke-CompilerProbe windows use-with-header -Arguments @('use_with_header.cpp', 'winapi.obj', '-o', 'use_with_header.exe')
Invoke-ProgramProbe windows run-with-header -Executable 'use_with_header.exe'
Invoke-CompilerProbe windows gmf-plus-std-workaround -Arguments @('-c', 'winmix.cppm', '-o', 'winmix.obj')
Invoke-CompilerProbe windows gmf-plus-std-link -Arguments @('use_winmix.cpp', 'winmix.obj', '-o', 'use_winmix.exe')
Invoke-ProgramProbe windows run-gmf-plus-std -Executable 'use_winmix.exe'
Invoke-CompilerProbe windows impl-interface -Arguments @('-c', 'winimpl_bad.cppm', '-o', 'winimpl_bad_iface.obj')
Invoke-CompilerProbe windows implementation-with-std-rejected -ExpectedFail -Arguments @('-c', 'winimpl_bad.cpp', '-o', 'winimpl_bad_impl.obj')
Invoke-CompilerProbe windows good-impl-interface -Arguments @('-c', 'winimpl_good.cppm', '-o', 'winimpl_good_iface.obj')
Invoke-CompilerProbe windows good-impl-workaround -Arguments @('-c', 'winimpl_good.cpp', '-o', 'winimpl_good_impl.obj')
Invoke-CompilerProbe windows good-impl-link -Arguments @('use_winimpl.cpp', 'winimpl_good_iface.obj', 'winimpl_good_impl.obj', '-o', 'use_winimpl.exe')
Invoke-ProgramProbe windows run-good-impl -Executable 'use_winimpl.exe'
Invoke-CompilerProbe windows header-in-purview-rejected -ExpectedFail -Arguments @('-c', 'winapi_purview.cppm', '-o', 'winapi_purview.obj')

# doctest stays in ordinary test TUs. -O2 avoids the unrelated logic_error bug.
$inc = $script:ProbeState.IncludeDir
$doctestCommon = @('-O2', '-I', $inc, '-DDOCTEST_CONFIG_USE_STD_HEADERS')
Invoke-CompilerProbe doctest math-interface -Arguments @('-O2', '-c', 'math.cppm', '-o', 'math.obj')
Invoke-CompilerProbe doctest include-first-link -Arguments ($doctestCommon + @('include_first.cpp', 'math.obj', '-o', 'include_first.exe'))
Invoke-ProgramProbe doctest run-include-first -Executable 'include_first.exe'
Invoke-CompilerProbe doctest import-first-rejected -ExpectedFail -Arguments ($doctestCommon + @('-c', 'import_first.cpp', '-o', 'import_first.obj'))
Invoke-CompilerProbe doctest plain-interface -Arguments @('-O2', '-c', 'plain.cppm', '-o', 'plain.obj')
Invoke-CompilerProbe doctest import-then-include-plain-link -Arguments ($doctestCommon + @('import_then_include_plain.cpp', 'plain.obj', '-o', 'import_then_include_plain.exe'))
Invoke-ProgramProbe doctest run-import-then-include-plain -Executable 'import_then_include_plain.exe'
Invoke-CompilerProbe doctest gmf-interface -Arguments @('-O2', '-I', $inc, '-c', 'testmod_gmf.cppm', '-o', 'testmod_gmf.obj')
Invoke-CompilerProbe doctest gmf-macro-consumer-rejected -ExpectedFail -Arguments ($doctestCommon + @('-c', 'gmf_no_include.cpp', '-o', 'gmf_no_include.obj'))
Invoke-CompilerProbe doctest gmf-with-include-link -Arguments ($doctestCommon + @('gmf_with_include.cpp', 'testmod_gmf.obj', '-o', 'gmf_with_include.exe'))
Invoke-ProgramProbe doctest run-gmf-with-include -Executable 'gmf_with_include.exe'
Invoke-CompilerProbe doctest testmod-purview-rejected -ExpectedFail -Arguments @('-O2', '-I', $inc, '-c', 'testmod_purview.cppm', '-o', 'testmod_purview.obj')
Invoke-CompilerProbe doctest implementation-interface -Arguments @('-O2', '-c', 'testimpl.cppm', '-o', 'testimpl_iface.obj')
Invoke-CompilerProbe doctest implementation-unit -Arguments @('-O2', '-I', $inc, '-c', 'testimpl.cpp', '-o', 'testimpl_impl.obj')
Invoke-CompilerProbe doctest implementation-link -Arguments ($doctestCommon + @('testimpl_user_test.cpp', 'testimpl_iface.obj', 'testimpl_impl.obj', '-o', 'testimpl_user_test.exe'))
Invoke-ProgramProbe doctest run-implementation -Executable 'testimpl_user_test.exe'

$state = $script:ProbeState
if ($state.Failed.Count -gt 0) {
    Write-Host ("FAILED {0}/{1}: {2}" -f $state.Failed.Count, $state.Total, ($state.Failed -join ', '))
    Write-Host "Logs and binaries remain in $runDir"
    exit 1
}
Write-Host ("PASS all {0} compile/link/run checks" -f $state.Total)
Write-Host "Logs and binaries remain in $runDir"
exit 0
