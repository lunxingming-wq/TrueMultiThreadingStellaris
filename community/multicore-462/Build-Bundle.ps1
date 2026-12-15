#Requires -Version 7.2
# Build and verify a small offline ZIP. No game directory is required.
[CmdletBinding()]
param()
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$root=$PSScriptRoot
& node "$root/build.js"
if ($LASTEXITCODE -ne 0) { throw 'HTML build failed' }
$zip='Stellaris-Multicore-462.zip'
$inputs=@('LICENSE','README.md','Stellaris-Multicore.html','Test-PluginLayout.ps1','Measure-StellarisCpu.ps1','timings.csv','cpu.csv')
$hashes=[ordered]@{}
foreach ($name in $inputs) {
    $hashes[$name]=(Get-FileHash -LiteralPath "$root/$name" -Algorithm SHA256).Hash
}
$stream=[IO.MemoryStream]::new()
try {
    $archive=[IO.Compression.ZipArchive]::new($stream,[IO.Compression.ZipArchiveMode]::Create,$true)
    try {
        foreach ($name in $inputs) {
            $bytes=[IO.File]::ReadAllBytes("$root/$name")
            $entry=$archive.CreateEntry($name,[IO.Compression.CompressionLevel]::Optimal)
            $entry.LastWriteTime=[DateTimeOffset]::new(2026,12,15,0,0,0,[TimeSpan]::Zero)
            $file=$entry.Open()
            try { $file.Write($bytes,0,$bytes.Length) } finally { $file.Dispose() }
        }
    } finally { $archive.Dispose() }
    $stream.Position=0
    $check=[IO.Compression.ZipArchive]::new($stream,[IO.Compression.ZipArchiveMode]::Read,$true)
    try {
        if ($check.Entries.Count -ne $inputs.Count) { throw 'ZIP size mismatch' }
        foreach ($name in $inputs) {
            $file=$check.GetEntry($name).Open()
            try {
                if ((Get-FileHash -InputStream $file).Hash -cne $hashes[$name]) { throw "Unexpected archive content $name" }
            } finally { $file.Dispose() }
        }
    } finally { $check.Dispose() }
    [IO.File]::WriteAllBytes("$root/$zip",$stream.ToArray())
} finally { $stream.Dispose() }
$hashes[$zip]=(Get-FileHash -LiteralPath "$root/$zip").Hash
$lines=foreach ($name in $hashes.Keys) { $hashes[$name].ToLowerInvariant()+'  '+$name }
[IO.File]::WriteAllText("$root/SHA256SUMS.txt",($lines -join [char]10)+[char]10)
Write-Output 'ZIP members verified against source files.'
