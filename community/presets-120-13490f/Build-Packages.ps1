#Requires -Version 7.2
# Build configuration-only packages from an explicit file list. No game paths or network access.
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$names = [ordered]@{
    'D' = 'D-fast-16t'
    'E' = 'E-auto-30'
    'F' = 'F-fast'
    'G' = 'G-smooth-auto'
    'H' = 'H-smooth-16t'
    'I' = 'I-balanced'
}
$shared = @('LICENSE', 'README.md', 'runs.csv')
$root = $PSScriptRoot
$output = Join-Path $root 'downloads'
[void][IO.Directory]::CreateDirectory($output)
$files = [Collections.Generic.List[string]]::new()
foreach ($name in $shared) { $files.Add($name) }
foreach ($id in $names.Keys) { $files.Add("config/$id.ini") }
foreach ($name in $files) {
    if (!(Test-Path -LiteralPath (Join-Path $root $name) -PathType Leaf)) { throw "Missing $name" }
}

foreach ($package in @($names.Keys) + @('all')) {
    $selected = if ($package -eq 'all') { $names.Keys } else { $package }
    $label = if ($package -eq 'all') { 'all' } else { $names[$package] }
    $relative = "downloads/TMTS-1.2.0-$label.zip"
    $entries = [ordered]@{}
    foreach ($name in $shared) { $entries[$name] = $name }
    foreach ($id in $selected) { $entries["$($names[$id])/stellaris_mt.ini"] = "config/$id.ini" }

    $stream = [IO.MemoryStream]::new()
    try {
        $archive = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Create, $true)
        try {
            foreach ($path in $entries.Keys) {
                $data = [IO.File]::ReadAllBytes((Join-Path $root $entries[$path]))
                $entry = $archive.CreateEntry($path, [IO.Compression.CompressionLevel]::Optimal)
                $entry.LastWriteTime = [DateTimeOffset]::new(2026, 12, 15, 0, 0, 0, [TimeSpan]::Zero)
                $payload = $entry.Open()
                try { $payload.Write($data, 0, $data.Length) } finally { $payload.Dispose() }
            }
        } finally { $archive.Dispose() }
        $stream.Position = 0
        $check = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Read, $true)
        try {
            if ($check.Entries.Count -ne $entries.Count) { throw "Wrong file count in $label" }
            foreach ($path in $entries.Keys) {
                $expected = (Get-FileHash -LiteralPath (Join-Path $root $entries[$path])).Hash
                $payload = $check.GetEntry($path).Open()
                try {
                    if ((Get-FileHash -InputStream $payload).Hash -cne $expected) { throw "Mismatch in $label/$path" }
                } finally { $payload.Dispose() }
            }
        } finally { $check.Dispose() }
        [IO.File]::WriteAllBytes((Join-Path $root $relative), $stream.ToArray())
        $files.Add($relative)
    } finally { $stream.Dispose() }
}
$hashes = foreach ($name in $files) {
    $hash = (Get-FileHash -LiteralPath (Join-Path $root $name)).Hash.ToLowerInvariant()
    "$hash  $name"
}
[IO.File]::WriteAllText((Join-Path $root 'SHA256SUMS.txt'), ($hashes -join [char]10) + [char]10)
Write-Output 'Built and verified six individual ZIPs and one bundle.'
