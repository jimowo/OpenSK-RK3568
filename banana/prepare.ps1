[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Data,
    [ValidateRange(1,32)][int]$Threads=6,
    [string]$Python="python",
    [string]$FFmpeg="ffmpeg.exe",
    [switch]$SkipAudio,
    [switch]$AudioOnly,
    [switch]$CityVisibility
)
$ErrorActionPreference="Stop"
if ($SkipAudio -and $AudioOnly) { throw 'Choose either -SkipAudio or -AudioOnly' }
$src=(Resolve-Path -LiteralPath $Data).Path
$root=(Resolve-Path "$PSScriptRoot/..").Path
$local="$root/local"
New-Item -ItemType Directory -Force "$local/data" | Out-Null
foreach($name in 'Skyrim.esm','Update.esm','Update.bsa','Skyrim - Meshes.bsa','Skyrim - Textures.bsa',
                 'Skyrim - Interface.bsa','Skyrim - Animations.bsa','Skyrim - Misc.bsa','Skyrim - Sounds.bsa',
                 'Strings/Skyrim_English.STRINGS'){
    if(!(Test-Path -LiteralPath "$src/$name" -PathType Leaf)){throw "Missing Skyrim 2011 Data/$name"}
}
if (!(Get-ChildItem -LiteralPath $src -File -Filter "Skyrim - Voices*.bsa")) { throw "Missing Skyrim voices" }
if (!$SkipAudio) {
    if (Test-Path -LiteralPath $FFmpeg -PathType Leaf) { $FFmpeg=(Resolve-Path -LiteralPath $FFmpeg).Path }
    else { $FFmpeg=(Get-Command $FFmpeg -CommandType Application -ErrorAction Stop).Source }
    & $FFmpeg -version | Out-Null
    if ($LASTEXITCODE) { throw 'FFmpeg check failed' }
}
if (!$AudioOnly) {
    & $Python -I -c "import sys; assert sys.version_info >= (3, 9)"
    if ($LASTEXITCODE) { throw 'Provide a working Python 3.9+ executable with -Python' }
}
$stem='OpenSK-Vita-1.3.0-windows'
$zip="$local/$stem.zip"
if(!(Test-Path $zip)){
    curl.exe -fLSs --retry 2 "https://github.com/j-w-i/OpenSK-Vita/releases/download/v1.3.0/$stem.zip" -o "$zip.part"
    if($LASTEXITCODE){throw "Download failed"}
    Move-Item -LiteralPath "$zip.part" -Destination $zip
}
if((Get-FileHash $zip -Algorithm SHA256).Hash -ne '5a34b2963c7be45cea5db7a97aba9db6328b6f07da4dc57e76e53db60d9a4f4d'){
    throw "Unexpected converter digest: $zip"
}
tar.exe -xf $zip -C $local "$stem/bin"
if($LASTEXITCODE){throw 'Converter extraction failed'}
$tools="$local/$stem/bin"
if (!$AudioOnly) {
    $skip=if($CityVisibility){'audio,voices'}else{'audio,voices,pvs'}
    & $Python -I -X utf8 "$root/scripts/convert_all.py" --data $src --bin $tools --out "$local/data" --lang English --threads $Threads --skip $skip
    if($LASTEXITCODE){throw 'Data conversion failed'}
}
# Convert effects and the opening quests' dialogue separately. No music or original archives go to the device.
if (!$SkipAudio) {
    $out="$local/audio"
    New-Item -ItemType Directory -Force $out | Out-Null
    & "$tools/osk-audio.exe" --data $src --out $out --only sounds --only voices --lang English --ffmpeg $FFmpeg
    if($LASTEXITCODE){throw 'Sound and voice conversion failed'}
    & "$tools/osk-soundscape.exe" --data $src --out $out
    if($LASTEXITCODE){throw 'Soundscape conversion failed'}
    foreach ($name in 'sounds.osk','voices.osk','soundscape.osk') {
        if ((Get-Item -LiteralPath "$out/$name").Length -le 0) { throw "Empty $name" }
        Copy-Item -LiteralPath "$out/$name" -Destination "$local/data/$name" -Force
    }
}
foreach ($name in 'records.osk','world_tamriel.osk','meshes.osk','textures.osk','startmenu.oswz','opensk_manifest.txt') {
    if (!(Test-Path -LiteralPath "$local/data/$name" -PathType Leaf)) { throw "Missing converted $name" }
}
Write-Output 'Local data ready. Keep the local directory private.'
