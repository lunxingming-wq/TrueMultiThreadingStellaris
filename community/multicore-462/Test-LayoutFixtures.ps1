#Requires -Version 7.2
# Offline fixtures. All placeholder files are plain text.
$ErrorActionPreference='Stop'
$root=Join-Path ([IO.Path]::GetTempPath()) ('tmts-layout-test-'+[guid]::NewGuid().ToString('N'))
$game=Join-Path $root 'test-game'
$other=Join-Path $root 'test-mod'
$null=New-Item -ItemType Directory -Path $game,$other
$checker=Join-Path $PSScriptRoot 'Test-PluginLayout.ps1'
$files=[ordered]@{
    "$game/stellaris.exe"='game'
    "$game/stellaris_mt.ini"="MTS_OPT_ALLOCATOR = 0"+[char]10+"MTS_OPT_ALLOCATOR = 1 # final"
    "$game/version.dll"='unknown'
    "$game/mimalloc-override.dll"='example'
    "$game/stellaris_mt.log"='stellaris_mt v1.2.0 initialized'
    "$other/version.dll"='unrelated'
    "$other/stellaris_mt.ini"='different'
}
try {
    foreach ($path in $files.Keys) { [IO.File]::WriteAllText($path,$files[$path]) }
    $test=& $checker -GameDirectory $game -OtherPackageDirectory $other -AsJson | ConvertFrom-Json
    if ($test.Plugin -ne 'Unknown' -or $test.Log -ne 'Unconfirmed' -or $test.IniAllocator -ne '1' -or
        $test.AllocatorFiles.Count -ne 1 -or ($test.ConflictingNames -join ',') -ne 'version.dll,stellaris_mt.ini') { throw 'Conflict check' }
    foreach ($path in $files.Keys) {
        if ([IO.File]::ReadAllText($path) -cne $files[$path]) { throw 'Changed fixture' }
    }
    $files["$other/version.dll"]='unknown'
    [IO.File]::WriteAllText("$other/version.dll",'unknown')
    $test=& $checker -GameDirectory $game -OtherPackageDirectory $other -AsJson | ConvertFrom-Json
    if (($test.ConflictingNames -join ',') -ne 'stellaris_mt.ini') { throw 'Identical file check' }
    $test=& $checker -GameDirectory $game -AsJson | ConvertFrom-Json
    if ($test.ConflictingNames.Count -or (($test | ConvertTo-Json) -match [regex]::Escape($root))) { throw 'Unexpected data' }
    'Read-only layout tests passed.'
} finally {
    foreach ($path in $files.Keys) {
        if ([IO.File]::Exists($path) -and [IO.File]::ReadAllText($path) -ceq $files[$path]) { Remove-Item -LiteralPath $path }
    }
    foreach ($item in $other,$game,$root) { [IO.Directory]::Delete($item,$false) }
}
