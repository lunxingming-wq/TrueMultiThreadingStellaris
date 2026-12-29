# Portable, read-only check. No environment changes, writes or network requests.
[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$GameDir, [switch]$Installed)
$ErrorActionPreference='Stop'
$gameSha='ACACAB222B23EAC42B350CE6F0EB951B036CDE3C6F282625DEE33B2B3E710F38'
$dllSha='F59B5FEA121FE38CA38FBDFE94B0DE725DC032AC47A513B26D523B8EAE932520'
$iniSha='BE55507AC763F52515334CD1AE399CCAC33B009CB6F116CF8FE1781B02D6527B'
$root=(Get-Item -LiteralPath $GameDir).FullName
$game=Join-Path $root 'stellaris.exe'
$dll=Join-Path $root 'version.dll'
$ini=Join-Path $root 'stellaris_mt.ini'
if (![Environment]::Is64BitOperatingSystem -or $env:SystemRoot -ne 'C:\Windows' -or
    [Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString() -ne 'X64'){
    throw 'Unsupported platform. This preview targets x64 Windows in C:\Windows.'
}
if(!(Test-Path -LiteralPath $game -PathType Leaf)){throw 'Select the directory containing stellaris.exe.'}
if((Get-FileHash -LiteralPath $game -Algorithm SHA256).Hash -ne $gameSha){
    throw 'Unrecognized game executable. Do not install 1227c on this game build.'
}
$logical=[Environment]::ProcessorCount
if($logical -gt 64 -or $logical -lt 4){Write-Warning 'Outside the usual logical CPU count range. Do not assume a speedup.'}
if(@([Environment]::GetEnvironmentVariables().Keys | Where-Object {$_ -like 'MTS_*'}).Count){
    Write-Warning 'MTS_* environment variables are present and can override the INI.'
}
if($Installed){
    if(!(Test-Path -LiteralPath $dll -PathType Leaf) -or (Get-FileHash -LiteralPath $dll).Hash -ne $dllSha){
        throw 'The installed version.dll does not match community 1227c preview 1.'
    }
    if(!(Test-Path -LiteralPath $ini -PathType Leaf)){throw 'Missing stellaris_mt.ini.'}
    if((Get-FileHash -LiteralPath $ini).Hash -ne $iniSha){Write-Warning 'Custom INI. Settings can differ from the tested profile.'}
    "1227c preview 1 DLL matches. Check the new game log after launch. Logical CPUs visible to this shell: $logical"
} else {
    foreach($name in 'version.dll','stellaris_mt.ini','stellaris_mt_files.txt'){
        if(Test-Path -LiteralPath (Join-Path $root $name)){throw "Existing $name. Identify it and back it up outside the game first. Do not overwrite another tool."}
    }
    "Known Stellaris 4.6.2 executable. No conflicting filenames detected. Logical CPUs visible to this shell: $logical. Runtime compatibility and speed remain untested on this PC."
}
