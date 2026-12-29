<#
Fast structure check for our own modules (about a second, changes nothing).
  powershell -File mt\tools\check_lab.ps1
Rules are explained in mt/LAB_GUIDE.md. lab_build.ps1 runs this first.
#>
$ErrorActionPreference = 'Stop'
$mt = (Resolve-Path -LiteralPath "$PSScriptRoot\..").ProviderPath
$bad = [Collections.Generic.List[string]]::new()
$bat = [IO.File]::ReadAllText("$mt\build.bat")
$dllPart = $bat.Substring(0, $bat.IndexOf('echo [6/7]'))
$suites = @(Get-Content "$mt\test\windows_test_suites.txt" | Where-Object { $_ -match '^test_\w+' } | ForEach-Object { $_.Trim() })
$ini = [IO.File]::ReadAllText("$mt\dist\stellaris_mt.ini.example")

# 1. Every source file is compiled and linked into the DLL.
foreach ($f in Get-ChildItem "$mt\src" -Filter *.cpp) {
    if (!$dllPart.Contains("src\$($f.Name)`"")) { $bad.Add("$($f.Name): not compiled in build.bat [4/7]") }
    if (!$dllPart.Contains("%OBJ%\$($f.BaseName).obj")) { $bad.Add("$($f.Name): not linked in build.bat [5/7]") }
}
# 2. Every registered module has a header, a test, a build block, a suite entry and documented switches.
$modules = @([regex]::Matches([IO.File]::ReadAllText("$mt\src\lab_modules.cpp"), '#include "((?:opt|diag|fix)_\w+)\.h"') | ForEach-Object { $_.Groups[1].Value })
if (!$modules.Count) { $bad.Add('lab_modules.cpp: no modules found') }
foreach ($m in $modules) {
    $test = "test_$($m -replace '^opt_','')"
    if ($m -eq 'diag_wave3') { $test = 'test_wave3' }
    if (!(Test-Path "$mt\test\$test.cpp")) { $bad.Add("${m}: missing test\$test.cpp"); continue }
    if (!$bat.Contains("%BUILD%\$test.exe")) { $bad.Add("${m}: $test has no build block in build.bat") }
    if ($test -notin $suites) { $bad.Add("${m}: $test missing from windows_test_suites.txt") }
    $code = [IO.File]::ReadAllText("$mt\src\$m.cpp") + [IO.File]::ReadAllText("$mt\src\$m.h")
    foreach ($k in ([regex]::Matches($code, 'L"(MTS_\w+)"') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)) {
        if ($ini -notmatch "(?m)^#?\s*$k\s*=") { $bad.Add("${m}: switch $k is not in stellaris_mt.ini.example") }
    }
}
# 3. Every test file is built and listed.
foreach ($t in Get-ChildItem "$mt\test" -Filter 'test_*.cpp') {
    if (!$bat.Contains("%BUILD%\$($t.BaseName).exe")) { $bad.Add("$($t.Name): not built by build.bat") }
    if ($t.BaseName -notin $suites) { $bad.Add("$($t.Name): missing from windows_test_suites.txt") }
}
if ($bad.Count) { $bad | ForEach-Object { "STRUCTURE $_" }; exit 1 }
"structure ok: $($modules.Count) modules, $($suites.Count) test suites"
