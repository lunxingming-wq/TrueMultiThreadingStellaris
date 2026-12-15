#Requires -Version 7.2
# MIT. Read-only layout check for TMTS. Does not load DLLs, launch the game or contact a server.
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $GameDirectory,
    [string] $OtherPackageDirectory,
    [switch] $AsJson
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Get-TopLevelFile([string] $Folder, [string] $Leaf) {
    $item = [IO.FileInfo]::new([IO.Path]::Combine($Folder, $Leaf))
    if (!$item.Exists) { return $null }
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "Linked file, check manually / 链接文件请手动确认 $Leaf"
    }
    return $item
}
function Get-LocalHash($Item) {
    if ($null -eq $Item) { return '' }
    if ($Item.Length -gt 64MB) { throw 'Oversized DLL / 文件过大，请手动确认' }
    return (Get-FileHash -LiteralPath $Item.FullName -Algorithm SHA256).Hash
}
function Get-CheckedDirectory([string] $Path) {
    $d = Get-Item -LiteralPath $Path
    if ($d -isnot [IO.DirectoryInfo] -or ($d.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Select a real local directory / 请选择实际目录'
    }
    return $d.FullName
}

$current = Get-CheckedDirectory $GameDirectory
if (!(Get-TopLevelFile $current 'stellaris.exe')) { throw 'Select the folder containing stellaris.exe / 未找到 stellaris.exe' }
$known = @{
    '89C3D2F157B16F07891D9854A787D5ADAD61E65AFEF003C759A417AF6808B2C0' = '1.2.0'
    'B0F40E44DA129EEAC34ACD79857D17E530D1AE05F4BFAF3A8129A696DDE0F3D8' = '1.1.0'
}
$plugin = Get-TopLevelFile $current 'version.dll'
$hash = Get-LocalHash $plugin
$version = if (!$hash) { 'Absent' } elseif ($known.ContainsKey($hash)) { $known[$hash] } else { 'Unknown' }
$messages = [Collections.Generic.List[string]]::new()
$overlaps = [Collections.Generic.List[string]]::new()
if ($version -eq 'Unknown') { $messages.Add('Unknown version.dll. Do not overwrite / 未知来源，请勿覆盖。') }
if ($version -eq '1.1.0') { $messages.Add('Old plugin. Use a matching INI / 旧插件请使用配套配置。') }
if ($OtherPackageDirectory) {
    $other = Get-CheckedDirectory $OtherPackageDirectory
    if ($other -eq $current) { throw 'Choose a separate, extracted package / 请选择独立解压目录' }
    foreach ($leaf in @('version.dll', 'stellaris_mt.ini')) {
        $file = Get-TopLevelFile $other $leaf
        $existing = Get-TopLevelFile $current $leaf
        if ($file -and $existing) {
            if ((Get-LocalHash $file) -cne (Get-LocalHash $existing)) {
                $overlaps.Add($leaf)
                $messages.Add("Different contents for $leaf. Do not overwrite / 文件同名且内容不同，请勿覆盖。")
            } else { $messages.Add("Identical / 同名文件内容一致 $leaf") }
        }
    }
    if (!(Get-TopLevelFile $other 'version.dll')) {
        $messages.Add('No version.dll in selected package root / 所选解压目录顶层没有 version.dll。')
    }
}
$ini = Get-TopLevelFile $current 'stellaris_mt.ini'
$requested = 'Unknown'
if ($ini -and $ini.Length -le 1MB) {
    foreach ($line in [IO.File]::ReadLines($ini.FullName)) {
        if ($line -match '^\s*MTS_OPT_ALLOCATOR\s*=\s*([01])\s*([#;].*)?$') { $requested = $Matches[1] }
    }
}
if ($null -ne [Environment]::GetEnvironmentVariable('MTS_OPT_ALLOCATOR')) {
    $messages.Add('Allocator environment override present in this shell / 当前终端存在分配器环境变量，游戏的启动环境可能不同。')
}
$log = Get-TopLevelFile $current 'stellaris_mt.log'
$logged = 'Unknown'
$state = 'Missing'
if ($log) {
    $state = 'Unconfirmed'
    if ($log.Length -le 8MB) {
        $text = [IO.File]::ReadAllText($log.FullName)
        $sessions = [regex]::Matches($text,'stellaris_mt v([0-9.]+) initialized')
        if ($sessions.Count -eq 1 -and $sessions[0].Groups[1].Value -ceq $version -and $plugin -and
            $log.LastWriteTimeUtc -ge $plugin.LastWriteTimeUtc -and $ini -and $log.LastWriteTimeUtc -ge $ini.LastWriteTimeUtc) {
            $state = 'VersionAndTimeMatch'
            if ($text -match 'OPT MODULE allocator\s+enabled=[01] installed=([01])\b') { $logged = $Matches[1] }
            if ($text -match 'hooks_failed=[1-9]') { $messages.Add('Module errors logged / 曾有模块安装失败，请核对日志。') }
        }
    }
}
if ($state -ne 'VersionAndTimeMatch') {
    $messages.Add('Log absent, stale or ambiguous. Runtime unknown / 日志缺失、过旧或不明确，无法判断本次运行情况。')
}
$markers = @(foreach ($name in @('MiMallocReplacer.dll','mimalloc-override.dll','mimalloc-redirect.dll')) {
    if (Get-TopLevelFile $current $name) { $name }
})
if ($markers.Count -gt 0 -and ($requested -eq '1' -or $logged -eq '1')) {
    $messages.Add('Other allocator files present. Check what actually runs. Compare G with I or E with F / 发现其他分配器文件，尚不能确认是否加载。可用 G 对比 I 或用 E 对比 F。')
}
[void]$messages.Add('Static checks cannot establish runtime compatibility / 静态检查无法证明运行时兼容。')
$result = [pscustomobject]@{
    Plugin = $version
    ConflictingNames = $overlaps.ToArray()
    IniAllocator = $requested
    Log = $state
    LoggedAllocator = $logged
    AllocatorFiles = $markers
    Notes = $messages.ToArray()
}
if ($AsJson) { $result | ConvertTo-Json -Depth 4 } else { $result | Format-List | Out-String -Width 145 }
