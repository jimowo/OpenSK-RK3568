[CmdletBinding()]
param([string]$Sdk = $(if ($env:OSK_SDK) { $env:OSK_SDK } else { "$PSScriptRoot/../../rgds-sdk" }))
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/..").Path
$elf = [IO.File]::ReadAllBytes("$root/build/opensk")
if ($elf.Length -lt 64 -or [BitConverter]::ToUInt32($elf,0) -ne 0x464c457f -or
    $elf[4] -ne 2 -or $elf[5] -ne 1 -or [BitConverter]::ToUInt16($elf,18) -ne 183) {
    throw 'Expected little-endian AArch64 ELF64'
}
Write-Output "ELF AArch64 $($elf.Length) bytes"
& "$Sdk/ziglang/zig.exe" cc -std=c11 -O2 -Wall -Wextra -Werror "-I$root/shared/include" "$PSScriptRoot/texture.c" "$PSScriptRoot/texture_test.c" -o "$root/build/banana/texture_test.exe"
if ($LASTEXITCODE) { throw 'Host test compile failed' }
& "$root/build/banana/texture_test.exe"
if ($LASTEXITCODE) { throw 'Host test failed' }
$gitDir = Split-Path (Get-Command git.exe).Source
$sh = "$gitDir/../bin/bash.exe"
if (!(Test-Path $sh)) { $sh=(Get-Command bash.exe).Source }
Push-Location $root
try {
    & $sh -n banana/OpenSK.sh
    if ($LASTEXITCODE) { throw 'Invalid shell launcher' }
    & $sh scripts/check_no_gl.sh
    if ($LASTEXITCODE) { throw 'Graphics guard failed' }
    $tracked = git ls-files --cached --others --exclude-standard -- local build '*.astc' '*.oswf' '*.oswz' '*.oss' '*.osk' '*.esm' '*.bsa' '*.esp' '*.vpk'
    if ($LASTEXITCODE -or $tracked) { throw "Unexpected private files: $tracked" }
    git diff --check HEAD
    if ($LASTEXITCODE) { throw 'Whitespace check failed' }
} finally { Pop-Location }
