#Requires -Version 5.1
# Use a new scratch directory outside your Workshop, mod directory and checkout.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Scratch,
    [string]$WorkshopRoot
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$tool = Join-Path $PSScriptRoot 'WorkshopFixes.ps1'
if (Test-Path -LiteralPath $Scratch) { throw 'Use a new scratch directory.' }
$Scratch = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Scratch)
if ($Scratch -match '(?i)\\steamapps\\workshop(\\|$)') { throw 'Use a separate scratch directory.' }
function Expect-Error([scriptblock]$Run, [string]$Needle) {
    try { & $Run | Out-Null }
    catch {
        if ($_.Exception.Message -like "*$Needle*") { return }
        throw
    }
    throw "Expected rejection matching $Needle"
}
$mock = Join-Path $Scratch 'mock'
$probe = Join-Path $mock '2652578379\common\decisions\99_MECR_overwrite_decisions.txt'
[void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($probe))
[IO.File]::WriteAllText($probe,'test fixture')
$output = Join-Path $Scratch 'output'
$fake = @{WorkshopRoot=$mock; Destination=$output}
$scan = @(& $tool @fake)
if (($scan | Where-Object Patch -eq 'MECR').Status -ne 'Changed' -or
    @($scan | Where-Object Status -eq 'Missing').Count -ne 2) { throw 'Unexpected discovery result.' }
Expect-Error { & $tool @fake -Action Generate -Include MECR } 'Changed'
Expect-Error { & $tool @fake -Action Generate -Include Scope } 'Missing'
Expect-Error { & $tool @fake -Action Generate } 'Select'
Expect-Error { & $tool -WorkshopRoot $mock -Action Generate -Include MECR -Destination $mock } 'outside'
if (Test-Path -LiteralPath $output) { throw 'Failed preflight wrote to disk.' }
'Offline refusal tests passed.'
if ($WorkshopRoot) {
    $real = @{WorkshopRoot=$WorkshopRoot;Destination=$output}
    $ready = @(& $tool @real | Where-Object Status -eq 'Ready')
    if (!$ready.Count) { throw 'No matching input scripts for integration tests.' }
    $kinds = @($ready | ForEach-Object Patch)
    $made = @(& $tool @real -Action Generate -Include $kinds)
    if ($made.Count -ne $kinds.Count) { throw 'Wrong output count.' }
    & $tool @real -Action Verify -Include $kinds | Out-Null
    Expect-Error { & $tool @real -Action Generate -Include $kinds } 'Already exists'
    [IO.File]::AppendAllText($made[0].Descriptor,"# scratch test")
    Expect-Error { & $tool @real -Action Verify -Include $kinds } 'Verification failed'
    "Local input tests passed for $($kinds -join ', '). Discard the altered scratch output."
}
