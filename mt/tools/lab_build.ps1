<#
Standard lab build: DLL, PE checks, every unit test. Never writes inside the source tree.
  powershell -File mt\tools\lab_build.ps1 -OutDir <new folder> [-Only test_a,test_b] [-Jobs 6] [-Toolchain <portable root>]
Reads mt\build.bat as the single source of truth. Independent test programs are compiled
and run side by side. Same source gives the same DLL hash (/Brepro).
Exit code 0 only when the DLL, the PE checks and all tests pass. Result: verify_summary.json
#>
param(
    [Parameter(Mandatory=$true)][string]$OutDir,
    [string[]]$Only = @(),
    [ValidateRange(1,32)][int]$Jobs = 6,
    [string]$Toolchain = $env:MTS_TOOLCHAIN
)
$ErrorActionPreference = 'Stop'
$mt = (Resolve-Path -LiteralPath "$PSScriptRoot\..").ProviderPath.TrimEnd('\') + '\'
if (($mt + [IO.Path]::GetFullPath($OutDir)) -match '[^\x20-\x7e]|[!%&^|<>]') { throw 'Use plain ASCII build and source paths for generated batches.' }
if (Test-Path -LiteralPath $OutDir) { throw "OutDir must be new: $OutDir" }
$out = (New-Item -ItemType Directory -Path $OutDir).FullName.TrimEnd('\')
if (($out + '\').StartsWith($mt, [StringComparison]::OrdinalIgnoreCase)) { throw 'OutDir is inside mt' }
$obj = (New-Item -ItemType Directory -Path "$out\obj").FullName
$clock = [Diagnostics.Stopwatch]::StartNew()
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$PSScriptRoot\check_lab.ps1"
if ($LASTEXITCODE -ne 0) { throw 'Structure check failed' }

if ($Toolchain) {
    $vs = (Get-ChildItem "$Toolchain\VC\Tools\MSVC" -Directory | Sort-Object Name -Descending | Select-Object -First 1).FullName
    $sdk = "$Toolchain\c\Include\10.0.22621.0"
    $env:Path = "$vs\bin\Hostx64\x64;$env:Path"
    $env:INCLUDE = "$vs\include;$sdk\ucrt;$sdk\shared;$sdk\um;$sdk\winrt"
    $env:LIB = "$vs\lib\x64;$Toolchain\c\um\x64;$Toolchain\c\ucrt\x64"
}
foreach ($tool in 'cl.exe','link.exe','ml64.exe','lib.exe','dumpbin.exe') {
    if (!(Get-Command $tool -ErrorAction SilentlyContinue)) { throw "Missing $tool. Use the Visual Studio x64 Native Tools Command Prompt." }
}
$env:CL = '/utf-8 /Brepro'; $env:LINK = '/Brepro'

$bat = [IO.File]::ReadAllText("${mt}build.bat") -replace "`r?`n", "`r`n"
$bat = $bat.Replace('set "ROOT=%~dp0"', "set `"ROOT=$mt`"").Replace('set "BUILD=%ROOT%build"', "set `"BUILD=$out`"").Replace('set "OBJ=%BUILD%\obj"', "set `"OBJ=$obj`"")
$bat = $bat.Replace('cl /nologo /c /O2 /Oi /EHsc', "cl /nologo /MP$Jobs /c /O2 /Oi /EHsc")
# Keep the linker map in the local build directory.
$bat = $bat.Replace('link /nologo /DLL /OPT:REF /OPT:ICF', 'link /nologo /DLL /MAP:"%BUILD%\stellaris_mt.map" /OPT:REF /OPT:ICF')
if (!$bat.Contains('stellaris_mt.map')) { throw 'link line in build.bat changed' }
if ($bat -match '(?im)^\s*(del |rd |rmdir )') { throw 'Destructive command in build.bat' }
$rx = '(?ms)^if exist "%ROOT%test\\(test_\w+)\.cpp" \(\r\n.*?^\)\r\n'
$blocks = @([regex]::Matches($bat, $rx))
$main = [regex]::Replace($bat, $rx, '')
[IO.File]::WriteAllText("$out\main.bat", $main, [Text.Encoding]::ASCII)
& cmd.exe /d /c "`"$out\main.bat`" > `"$out\main.log`" 2>&1"
if ($LASTEXITCODE -ne 0) { Get-Content "$out\main.log" | Select-String 'error|fatal' | Select-Object -First 15; throw 'DLL build failed' }
$dllSec = [int]$clock.Elapsed.TotalSeconds

function Invoke-Parallel($items, [scriptblock]$start) {
    $run = @(); $left = [Collections.Generic.Queue[object]]::new(); $items | ForEach-Object { $left.Enqueue($_) }
    while ($left.Count -or $run.Count) {
        while ($left.Count -and $run.Count -lt $Jobs) { $i = $left.Dequeue(); $p = & $start $i; $null = $p.Handle; $run += [pscustomobject]@{ Item = $i; P = $p; T = [Diagnostics.Stopwatch]::StartNew() } }
        Start-Sleep -Milliseconds 40
        $stay = @()
        foreach ($r in $run) {
            if ($r.P.HasExited) { [pscustomobject]@{ Test = $r.Item; Exit = $r.P.ExitCode; Ms = $r.T.ElapsedMilliseconds } }
            elseif ($r.T.Elapsed.TotalSeconds -gt 300) { $r.P.Kill(); [pscustomobject]@{ Test = $r.Item; Exit = 'timeout'; Ms = $r.T.ElapsedMilliseconds } }
            else { $stay += $r }
        }
        $run = $stay
    }
}

$names = @($blocks | ForEach-Object { $_.Groups[1].Value })
if ($Only.Count) { $names = @($names | Where-Object { $_ -in $Only }) }
$head = "@echo off`r`nsetlocal enabledelayedexpansion`r`nset `"ROOT=$mt`"`r`nset `"BUILD=$out`"`r`nset `"OBJ=$obj`"`r`n" +
        "set `"MIMALLOC_INC=/I`"${mt}third_party\mimalloc\include`"`"`r`nset `"MIMALLOC_OBJ=`"$obj\mimalloc_static.obj`"`"`r`n"
$null = New-Item -ItemType Directory "$out\logs", "$out\cwd"
foreach ($b in $blocks) { [IO.File]::WriteAllText("$out\logs\$($b.Groups[1].Value).bat", $head + $b.Value + "exit /b 0`r`n", [Text.Encoding]::ASCII) }
# One job builds a suite and runs it at once. Long suites go first so nothing waits on them at the end.
$long = 'test_distmatrix','test_s7_interior','test_s9c_ship_dmgmath','test_v314_alloc_math'
$queue = @($long | Where-Object { $_ -in $names }) + @($names | Where-Object { $_ -notin $long })
if (!$Only.Count -or 'test_hook' -in $Only) { $queue = @('test_hook') + $queue }
# These assert speed or timing, which means nothing next to other programs: built with the rest, run alone afterwards.
$timed = @('test_scheduler','test_v314_scheduler','test_allocator','test_daily','test_s4_micro' | Where-Object { $_ -in $queue })
$startSuite = { param($n)
    $null = New-Item -ItemType Directory "$out\cwd\$n\build\w_scaffold" -Force
    Copy-Item "$out\stellaris_mt.dll" "$out\cwd\$n\build\stellaris_mt.dll"
    $make = if ($n -eq 'test_hook') { '' } else { "call `"$out\logs\$n.bat`" > `"$out\logs\$n.build.log`" 2>&1`r`nif errorlevel 1 exit /b 99`r`n" }
    $run = "`"$out\$n.exe`" > `"$out\logs\$n.log`" 2>&1`r`nexit /b %errorlevel%`r`n"
    if ($n -in $timed) { if ($script:quiet) { $make = '' } else { $run = "exit /b 0`r`n" } }
    [IO.File]::WriteAllText("$out\logs\$n.run.bat", "@echo off`r`n$make$run", [Text.Encoding]::ASCII)
    Start-Process cmd.exe -ArgumentList "/d /c `"`"$out\logs\$n.run.bat`"`"" -WorkingDirectory "$out\cwd\$n" -WindowStyle Hidden -PassThru }
$quiet = $false
$ran = @(Invoke-Parallel $queue $startSuite)
$badBuild = @($ran | Where-Object { $_.Exit -eq 99 })
$quiet = $true
foreach ($n in $timed) {
    if ($n -in $badBuild.Test) { continue }
    $ran = @($ran | Where-Object { $_.Test -ne $n }) + @(Invoke-Parallel @($n) $startSuite)
}
$badRun = @($ran | Where-Object { $_.Exit -ne 0 -and $_.Exit -ne 99 })
foreach ($x in $badBuild) { "BUILD FAIL $($x.Test)"; Get-Content "$out\logs\$($x.Test).build.log" | Select-String 'error' | Select-Object -First 4 }
foreach ($x in $badRun) { "TEST FAIL $($x.Test) exit=$($x.Exit)"; Get-Content "$out\logs\$($x.Test).log" -Tail 6 }

$dll = "$out\version.dll"
$imports = @(& dumpbin.exe /nologo /imports $dll | Select-String '^\s+[\w.-]+\.dll\s*$' | ForEach-Object { $_.Line.Trim().ToUpperInvariant() })
$exports = @(& dumpbin.exe /nologo /exports $dll | Select-String '^\s+\d+\s+[0-9A-F]+\s+(?:[0-9A-F]+\s+)?\S+\s*(?:\(forwarded to )?' | Where-Object { $_.Line -notmatch '^\s*\d+\s+(?:ordinal|number of)' }).Count
$badPe = @($imports | Where-Object { $_ -notin 'KERNEL32.DLL','ADVAPI32.DLL','USER32.DLL' }).Count -gt 0 -or !$imports.Count -or $exports -ne 17
$passed = $ran.Count - $badBuild.Count - $badRun.Count
$manifest = @(Get-Content -LiteralPath "$mt\test\windows_test_suites.txt" | Where-Object { $_ -match '^test_\w+' } | ForEach-Object { $_.Trim() })
if (!$Only.Count -and (Compare-Object $manifest @($ran.Test))) { throw 'Test matrix incomplete' }
$ok = $passed -eq $queue.Count -and $passed -gt 0 -and !$badPe
[pscustomobject]@{
    ok = $ok; dll_sha256 = (Get-FileHash $dll).Hash; dll_bytes = (Get-Item $dll).Length; imports = $imports; exports = $exports
    tests_passed = $passed; tests_total = $queue.Count; build_failed = @($badBuild.Test); test_failed = @($badRun.Test)
    warnings = @(Get-Content "$out\main.log" | Select-String 'warning C').Count; seconds = [int]$clock.Elapsed.TotalSeconds; tests = $ran
} | ConvertTo-Json -Depth 4 | Set-Content "$out\verify_summary.json" -Encoding UTF8
"dll=${dllSec}s total=$([int]$clock.Elapsed.TotalSeconds)s passed=$passed/$($queue.Count) exports=$exports imports=$($imports.Count) sha=$((Get-FileHash $dll).Hash.Substring(0,12)) ok=$ok"
if (!$ok) { exit 1 }
