#Requires -Version 7.2
# Rebuild both community ZIPs. No game directory, writable profile or network needed.
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
function New-OfflinePackage([string]$Folder,[string]$Name,[string[]]$Members) {
    $dir=Join-Path $PSScriptRoot $Folder
    $hashes=[ordered]@{}
    $buf=[IO.MemoryStream]::new()
    try {
        $zip=[IO.Compression.ZipArchive]::new($buf,'Create',$true)
        try {
            foreach ($member in $Members) {
                $source=Join-Path $dir $member
                $hashes[$member]=(Get-FileHash -LiteralPath $source).Hash
                $entry=$zip.CreateEntry($member,[IO.Compression.CompressionLevel]::Optimal)
                $entry.LastWriteTime=[DateTimeOffset]::new(2026,12,28,0,0,0,[TimeSpan]::Zero)
                $writer=$entry.Open()
                try {
                    $bytes=[IO.File]::ReadAllBytes($source)
                    $writer.Write($bytes,0,$bytes.Length)
                } finally { $writer.Dispose() }
            }
        } finally { $zip.Dispose() }
        $buf.Position=0
        $check=[IO.Compression.ZipArchive]::new($buf,'Read',$true)
        try {
            if($check.Entries.Count -ne $Members.Count){throw 'Unexpected member count'}
            foreach($member in $Members) {
                $file=$check.GetEntry($member).Open()
                try {
                    if((Get-FileHash -InputStream $file).Hash -cne $hashes[$member]){throw "Corrupt member $member"}
                } finally { $file.Dispose() }
            }
        } finally { $check.Dispose() }
        [IO.File]::WriteAllBytes("$dir/$Name",$buf.ToArray())
    } finally { $buf.Dispose() }
    $hashes[$Name]=(Get-FileHash -LiteralPath "$dir/$Name").Hash
    $lines=foreach($key in $hashes.Keys){$hashes[$key].ToLowerInvariant()+'  '+$key}
    [IO.File]::WriteAllText("$dir/SHA256SUMS.txt",($lines -join [char]10)+[char]10)
    Write-Output "$Name  $($hashes[$Name])"
}
foreach($script in 'test-time.js','stall-check/test.js','stall-check/build.js'){
    & node "$PSScriptRoot/$script"
    if($LASTEXITCODE){throw "Failed $script"}
}
New-OfflinePackage ui-cleanup Stellaris-UI-Cleanup-Source.zip @('LICENSE','README.md','cleanup.hpp','test.cpp','measurements.csv')
New-OfflinePackage stall-check Stellaris-Stall-Check.zip @('LICENSE','README.md','Stellaris-Stall-Check.html')
