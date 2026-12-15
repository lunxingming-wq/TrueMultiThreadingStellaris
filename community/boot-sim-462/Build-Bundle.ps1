#Requires -Version 7.2
# Regenerate the offline tool and check the ZIP against its original files.
$ErrorActionPreference='Stop'
$root=$PSScriptRoot
& node.exe "$root/build.js"
if($LASTEXITCODE){throw 'Page build failed'}
& node.exe "$root/test.js"
if($LASTEXITCODE){throw 'Unit tests failed'}
$inputs=@('Stellaris-Boot-Sim.html','README.md','runs.csv','LICENSE')
$hashes=[ordered]@{}
$z=[IO.MemoryStream]::new()
try{
    $zip=[IO.Compression.ZipArchive]::new($z,'Create',$true)
    try{
        foreach($name in $inputs){
            $entry=$zip.CreateEntry($name,'Optimal')
            $entry.LastWriteTime=[DateTimeOffset]::new(2026,12,16,0,0,0,[timespan]::Zero)
            $h=(Get-FileHash -LiteralPath "$root/$name" -Algorithm SHA256).Hash
            $hashes[$name]=$h.ToLowerInvariant()
            $stream=$entry.Open()
            try{$stream.Write([IO.File]::ReadAllBytes("$root/$name"))}finally{$stream.Dispose()}
        }
    }finally{$zip.Dispose()}
    $z.Position=0
    $zip=[IO.Compression.ZipArchive]::new($z,'Read',$true)
    try{
        if($zip.Entries.Count -ne $inputs.Count){throw 'Unexpected ZIP size'}
        foreach($name in $inputs){
            $stream=$zip.GetEntry($name).Open()
            try{if((Get-FileHash -InputStream $stream).Hash -ne $hashes[$name]){throw "Corrupt ZIP member $name"}}
            finally{$stream.Dispose()}
        }
    }finally{$zip.Dispose()}
    $name='Stellaris-Boot-Sim-462.zip'
    [IO.File]::WriteAllBytes("$root/$name",$z.ToArray())
    $hashes[$name]=(Get-FileHash -LiteralPath "$root/$name").Hash.ToLowerInvariant()
}finally{$z.Dispose()}
$lines=foreach($name in $hashes.Keys){ $hashes[$name]+'  '+$name }
[IO.File]::WriteAllText("$root/SHA256SUMS.txt",($lines -join [char]10)+[char]10)
'Bundle verified.'