param([Parameter(Mandatory)][ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9@._-]*$')][string]$Device,
      [string]$Identity="$HOME/.ssh/rgds",[switch]$DataOnly,[switch]$Publish,[switch]$CacheOnly)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/..").Path
$remote='/data/roms/ports/opensk-banana'
if ($CacheOnly -and ($DataOnly -or $Publish)) { throw 'Install the optional cache separately' }
if ($DataOnly -and $Publish) { throw 'Install data before publishing' }
if (!(Test-Path -LiteralPath $Identity -PathType Leaf)) { throw "Missing identity file $Identity" }
$opts=@('-i',$Identity,'-o','BatchMode=yes','-o','ConnectTimeout=8')
function Invoke-Remote([string]$Command){
    $out=& ssh @opts $Device $Command
    if($LASTEXITCODE){throw "Device failed ($LASTEXITCODE): $out $Command"}
    $out
}
function Copy-Private([string]$Path,[string]$Dest){
    & scp -O -q @opts $Path "${Device}:$Dest"
    if($LASTEXITCODE){throw "Transfer failed: $Dest"}
}
# Reject an incompatible conversion before contacting the device or updating any data.
if($DataOnly){
    $folder="$root/local/data"
    $manifest=Get-Content -LiteralPath "$folder/opensk_manifest.txt"
    foreach ($format in 'records 26','scripts 3','world 3','meshes 8','ui 9','physics 6') {
        if ($manifest -cnotcontains "format $format") {throw "Expected format $format"}
    }
    $packs=@{}
    foreach ($line in $manifest) {
        if (!$line.StartsWith('file ')) {continue}
        if ($line -cnotmatch '^file ([a-z0-9_]+\.(?:osk|oswf|oswz)) (\d+)$') {throw 'Unexpected file in manifest'}
        $name,$size=$Matches[1],[long]$Matches[2]
        if ($packs.ContainsKey($name)) {throw "Duplicate file: $name"}
        $file=Get-Item -LiteralPath "$folder/$name" -Force
        if ($file.PSIsContainer -or $size -le 0 -or $file.Length -ne $size) {throw "Local size mismatch: $name"}
        if ($name -eq 'music.osk') {throw 'Regenerate the local manifest with banana/prepare.ps1'}
        $packs[$name]=$file
    }
    foreach($name in 'records.osk','scripts.osk','quest_ai.osk','chargen.osk','actors.osk','anims.osk',
                     'meshes.osk','textures.osk','world_tamriel.osk','startmenu.oswz','messagebox.oswz'){
        if(!$packs.ContainsKey($name)){throw "Missing $name in manifest"}
    }
    foreach ($name in 'sounds.osk','voices.osk','soundscape.osk') {
        if (Test-Path -LiteralPath "$folder/$name" -PathType Leaf) {
            $packs[$name]=Get-Item -LiteralPath "$folder/$name"
            if (!$packs[$name].Length) {throw "Empty $name"}
        }
    }
    $files=@($packs.Values | Sort-Object Name) + @(Get-Item "$folder/opensk_manifest.txt")
}
# A failed transport cannot overwrite a working executable or a pack in place.
# The game and installer check one another again after acquiring their locks.
Invoke-Remote ('set -eu; test "$(uname -m)" = aarch64; test -d /data/roms/ports; test ! -L '+$remote+'; mkdir -p '+$remote+'; cd '+$remote+'; test ! -e /run/opensk-banana; for d in data saves logs bin; do test ! -L "$d"; mkdir -p "$d"; done; mkdir .deploying')
try {
    Invoke-Remote 'test ! -e /run/opensk-banana'
    if($CacheOnly){
        $cache="$root/local/world.astc"
        $hash=(Get-FileHash -LiteralPath $cache -Algorithm SHA256).Hash.ToLowerInvariant()
        Copy-Private $cache "$remote/.deploying/world.astc.part"
        Invoke-Remote "set -eu; cd $remote/.deploying; echo '$hash  world.astc.part' | sha256sum -c -; mv world.astc.part ../data/world.astc"
        return
    }
    if($DataOnly){
        $hashes=@{}
        Invoke-Remote "cd $remote/data && (sha256sum *.osk *.oswf *.oswz opensk_manifest.txt 2>/dev/null || true)" | ForEach-Object {
            if($_ -match '^([0-9a-f]{64})\s+([A-Za-z0-9_.-]+)$'){$hashes[$Matches[2]]=$Matches[1]}
        }
        foreach($file in $files){
            $n=$file.Name
            if($n -notmatch '^[a-z0-9_]+\.(osk|oswf|oswz)$|^opensk_manifest\.txt$'){throw "Unexpected name: $n"}
            $hash=(Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
            if($hashes[$n] -eq $hash){continue}
            Write-Output "Copy $n ($($file.Length) bytes)"
            Copy-Private $file.FullName "$remote/.deploying/$n.part"
            Invoke-Remote "set -eu; cd $remote/.deploying; echo '$hash  $n.part' | sha256sum -c -; mv $n.part ../data/$n"
        }
        Write-Output "Verified $($files.Count) files"
        return
    }
    if (!(Test-Path "$root/build/opensk" -PathType Leaf)) { throw 'Run banana/build.ps1 first' }
    if ($Publish) {
        Invoke-Remote ('set -eu; cd '+$remote+'; test ! -L ../OpenSK.sh; if test -e ../OpenSK.sh; then grep -q "^# BananaOS runs this script with the front end" ../OpenSK.sh || { echo "Existing OpenSK.sh is not ours"; exit 1; }; fi')
    }
    foreach($item in @(@("$root/build/opensk","opensk"),@("$PSScriptRoot/OpenSK.sh","launch.sh"))){
        $path,$dst=$item
        $hash=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
        Copy-Private $path "$remote/.deploying/$dst"
        Invoke-Remote "set -eu; cd $remote/.deploying; echo '$hash  $dst' | sha256sum -c -"
    }
    Invoke-Remote "set -eu; cd $remote; sh -n .deploying/launch.sh; sh .deploying/launch.sh --check; mv .deploying/opensk bin/opensk; mv .deploying/launch.sh launch.sh"
    if($Publish){
        Invoke-Remote "set -eu; cd $remote; cp launch.sh .deploying/public; chmod +x .deploying/public; mv .deploying/public ../OpenSK.sh; cmp launch.sh ../OpenSK.sh"
    }
} finally {
    # Only the staging directory created by this invocation contains transient files.
    Invoke-Remote "set -eu; cd $remote/.deploying; rm -f ./*.part ./launch.sh ./opensk ./public; cd ..; rmdir .deploying"
}
