#Requires -Version 5.1
# Windows. No network, Workshop writes, playset edits or in-place updates.
[CmdletBinding()]
param(
    [string]$WorkshopRoot,
    [string]$Destination = (Join-Path $PSScriptRoot 'build'),
    [ValidateSet('Inspect','Generate','Verify')][string]$Action = 'Inspect',
    [ValidateSet('Jutta','Scope','MECR')][string[]]$Include
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$utf8 = [Text.UTF8Encoding]::new($false,$true)

function Find-WorkshopRoot {
    $steam = (Get-ItemProperty -LiteralPath 'HKCU:\Software\Valve\Steam' -Name SteamPath -ErrorAction SilentlyContinue)
    if (!$steam) { throw 'Specify -WorkshopRoot with your Steam workshop\content\281990 directory.' }
    $homePath = $steam.SteamPath.Replace('/','\')
    $libraries = @($homePath)
    $vdf = Join-Path $homePath 'steamapps\libraryfolders.vdf'
    if (Test-Path -LiteralPath $vdf -PathType Leaf) {
        foreach ($line in [IO.File]::ReadLines($vdf)) {
            if ($line -match '^\s*"path"\s+"([^"]+)"') {
                $libraries += $Matches[1].Replace('\\','\').Replace('/','\')
            }
        }
    }
    $roots = @($libraries | ForEach-Object {
        if ($_ -match '^[a-zA-Z]:\\') {
            $candidate = Join-Path $_ 'steamapps\workshop\content\281990'
            if (Test-Path -LiteralPath $candidate -PathType Container) {
                (Get-Item -LiteralPath $candidate).FullName
            }
        }
    } | Sort-Object -Unique)
    if ($roots.Count -ne 1) { throw 'Steam library missing or ambiguous. Specify -WorkshopRoot (workshop\content\281990).' }
    return $roots[0]
}

function Get-ByteHash([byte[]]$Bytes) {
    $sha = [Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($sha.ComputeHash($Bytes)).Replace('-','') }
    finally { $sha.Dispose() }
}

$items = @(
    [pscustomobject]@{
        Kind='Jutta'; Id='3482003950'; Key='stellar_local_jutta_checks'
        Name='本地修正 - Jutta 舰队领袖检查'; Parent='jutta2.0'
        Relative='events\jutta_event.txt'
        Hash='15D806AD21B74CA3FA58E4E983CE3D60902B176D3FC96C95073EAEBE3B216202'
        Result='B2F793BD37A06173D4FBFFA63C9FB65CBAFF03BB0E9BD5936319F48A9AB39EFA'
    },
    [pscustomobject]@{
        Kind='Scope'; Id='3361400863'; Key='stellar_local_luoli_scope'
        Name='本地修正 - 受击事件作用域'; Parent='新大类：萝莉'
        Relative='common\on_actions\luoli_on.txt'
        Hash='128335048C65D74AD22C5F43D4611774EEEDA1210CBF5CD557B7FCD783B760A6'
        Result='83085C60336340003FDE98974015DAA36C6EF6A5D84EA6D3A5552F260B8D220D'
    },
    [pscustomobject]@{
        Kind='MECR'; Id='2652578379'; Key='stellar_local_mecr_decisions'
        Name='本地修正 - MECR 行星决议'; Parent='MECR'
        Relative='common\decisions\99_MECR_overwrite_decisions.txt'
        Hash='74D84C9519FC76FD050D17476D0F108289C8EC87877FA1BE307B2ED8D116060A'
        Result='E7939DCE6D2C8FC6CC40FAFCC817B1327D8C25D2AE0A5572B1C22BB1DC32F20A'
    }
) | Where-Object { !$Include -or $Include -contains $_.Kind }

function Convert-JuttaConditions([string]$text) {
    $lines = [Collections.Generic.List[string]]::new([string[]]($text -split '\r\n'))
    $targets = @(2484,2400,2355,2316,2266,2226)  # Apply from the bottom to preserve source line numbers.
    foreach($number in $targets) {
        $i = $number-1
        if($lines[$i] -notmatch '^(\s*)leader = \{$') { throw "Unexpected Jutta condition at $number" }
        $indent = $Matches[1]
        if($lines[$i+1] -notmatch '^\s*has_(trait|leader_flag) = ' -or $lines[$i+2].Trim() -ne '}') {
            throw "Not a leader trigger at $number"
        }
        # Check the cheaper combat condition first. Preserve the AND and all operands.
        if($number -in 2266,2316) {
            if($lines[$i+3].Trim() -ne 'is_in_combat = yes') {throw 'Unexpected combat condition'}
            $combat = $lines[$i+3]
            $lines.RemoveAt($i+3)
            $lines.Insert($i, $combat)
            $i++
        }
        $lines.Insert($i, ($indent + 'exists = leader'))
    }
    return $lines -join [environment]::NewLine
}

function Convert-DamageEvent([string]$text) {
    # The recipient of on_damage_taken is a ship. Retain the monthly and scripted country calls.
    $lines = $text -split '\r\n'
    if($lines[92].Trim() -ne 'on_damage_taken = {' -or $lines[94].Trim() -ne 'luoli_fy.1' -or
       $lines[95].Trim() -ne 'luoli_zhongyan_on.2' -or $lines[34].Trim() -ne 'luoli_zhongyan_on.2') {
        throw 'Unexpected on_damage_taken block'
    }
    $lines[95] = '        # Country event luoli_zhongyan_on.2 runs on the country monthly pulse.'
    return $lines -join [environment]::NewLine
}

function Write-NewUtf8File([string]$path, [string]$content) {
    $file = [IO.File]::Open($path,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
    try {
        $bytes = $utf8.GetBytes($content)
        $file.Write($bytes,0,$bytes.Length)
    } finally { $file.Dispose() }
}

function Assert-NoLink([string]$Path) {
    $part = $Path
    while ($part) {
        if ((Test-Path -LiteralPath $part) -and
            ((Get-Item -LiteralPath $part -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Choose a plain local path without links: $part"
        }
        $part = [IO.Path]::GetDirectoryName($part)
    }
}

if (!$WorkshopRoot) { $WorkshopRoot = Find-WorkshopRoot }
if (!(Test-Path -LiteralPath $WorkshopRoot -PathType Container)) { throw 'Workshop root missing.' }
$sourcePath = (Get-Item -LiteralPath $WorkshopRoot).FullName.TrimEnd('\') + '\'
$destinationPath = [IO.Path]::GetFullPath($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination))
if ($Action -ne 'Inspect') {
    if (!$Include) { throw 'Select at least one patch with -Include Jutta,Scope,MECR or a subset.' }
    if (($destinationPath+'\').StartsWith($sourcePath,[StringComparison]::OrdinalIgnoreCase) -or
        $destinationPath -match '(?i)\\steamapps\\workshop(\\|$)') {
        throw 'Choose a destination outside the Steam Workshop.'
    }
    Assert-NoLink $destinationPath
}
# Build the entire plan and validate all hashes before any writes.
$plan = foreach ($item in $items) {
    $source = Join-Path (Join-Path $sourcePath $item.Id) $item.Relative
    $status = 'Missing'
    if (Test-Path -LiteralPath $source -PathType Leaf) {
        $bytes = [IO.File]::ReadAllBytes($source)
        $status = if ((Get-ByteHash $bytes) -eq $item.Hash) { 'Ready' } else { 'Changed' }
    }
    if ($Action -eq 'Inspect') {
        [pscustomobject]@{Patch=$item.Kind; Workshop=$item.Id; Status=$status; Mod=$item.Parent}
        continue
    }
    if ($status -ne 'Ready') { throw "$($item.Kind) is $status. Disable any existing override pending review." }
    $text = $utf8.GetString($bytes)
    $edited = switch ($item.Kind) {
        'Jutta' { Convert-JuttaConditions $text }
        'Scope' { Convert-DamageEvent $text }
        'MECR'  {
            if ($text[0] -ne [char]0xFEFF) { throw 'MECR BOM was not found.' }
            $text.Substring(1)
        }
    }
    if ((Get-ByteHash ($utf8.GetBytes($edited))) -ne $item.Result) { throw "Unexpected output for $($item.Kind)" }
    $folder = Join-Path $destinationPath $item.Key
    $definition = $folder+'.mod'
    $target = Join-Path $folder $item.Relative
    $inner = Join-Path $folder 'descriptor.mod'
    $desc = @(
        'version="1.0.0"'
        'tags={ "Fixes" }'
        ('name="{0}"' -f $item.Name)
        'supported_version="4.6.*"'
        ('dependencies={{ "{0}" }}' -f $item.Parent)
        ''
    ) -join [environment]::NewLine
    $outer = $desc + ('path="mod/{0}"' -f $item.Key) + [environment]::NewLine
    if ($Action -eq 'Generate' -and ((Test-Path -LiteralPath $folder) -or (Test-Path -LiteralPath $definition))) {
        throw "Already exists. No files were overwritten: $folder"
    }
    [pscustomobject]@{Item=$item; Def=$definition; Target=$target; Text=$edited; Inner=$inner; Desc=$desc; Outer=$outer}
}
if ($Action -eq 'Inspect') { $plan; return }
foreach ($op in $plan) {
    if ($Action -eq 'Generate') {
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($op.Target))
        Assert-NoLink ([IO.Path]::GetDirectoryName($op.Target))
        Write-NewUtf8File $op.Target $op.Text
        Write-NewUtf8File $op.Inner $op.Desc
        Write-NewUtf8File $op.Def $op.Outer
    }
    foreach ($pair in @(@($op.Target,$op.Text),@($op.Inner,$op.Desc),@($op.Def,$op.Outer))) {
        Assert-NoLink $pair[0]
        if ((Get-FileHash -LiteralPath $pair[0] -Algorithm SHA256).Hash -ne (Get-ByteHash ($utf8.GetBytes($pair[1])))) {
            throw "Verification failed: $($pair[0])"
        }
    }
    [pscustomobject]@{Patch=$op.Item.Kind; Status='Verified'; Descriptor=$op.Def; SHA256=$op.Item.Result}
}
