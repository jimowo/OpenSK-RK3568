[CmdletBinding()]
param(
    [string]$Sdk = $(if ($env:OSK_SDK) { $env:OSK_SDK } else { "$PSScriptRoot/../../rgds-sdk" }),
    [string]$Python = 'python',
    [switch]$CheckOnly
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/..").Path
Push-Location $root
try {
    if (!(Test-Path local/data/textures.osk -PathType Leaf)) { throw 'Convert local data first' }
    New-Item -Type Directory -Force build/banana | Out-Null
    & "$Sdk/ziglang/zig.exe" cc -shared -O3 -Ishared/include banana/texture.c banana/encode_host.c -o build/banana/encode.dll
    if ($LASTEXITCODE) { throw 'Host decoder build failed' }
    if (!$CheckOnly) {
        & $Python banana/astc.py
        if ($LASTEXITCODE) { throw 'Cache generation failed' }
    }
    & $Python banana/astc.py --check
    if ($LASTEXITCODE) { throw 'Cache check failed' }
} finally {
    Pop-Location
}
