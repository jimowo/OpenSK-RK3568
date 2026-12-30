[CmdletBinding()]
param(
    [string]$Sdk = $(if ($env:OSK_SDK) { $env:OSK_SDK } else { "$PSScriptRoot/../../rgds-sdk" }),
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9@._-]*$')][string]$Device,
    [string]$Identity = "$HOME/.ssh/rgds"
)
# Standalone AArch64 tests. No game input, GPU switch or permanent installation.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/..").Path
$zig = (Resolve-Path "$Sdk/ziglang/zig.exe").Path
$engine = "$root/build/banana/engine"
$bin = "$root/build/banana/armtests"
if (!(Test-Path -LiteralPath "$engine/libosk_world.a" -PathType Leaf)) { throw 'Build OpenSK with banana/build.ps1 first' }
if ($Device -and !(Test-Path -LiteralPath $Identity -PathType Leaf)) { throw "Missing identity file $Identity" }
New-Item -ItemType Directory -Force -Path $bin | Out-Null
$names = @('gfx_test_alloc','gfx_test_sort','gfx_test_lodcut','gfx_test_lodranges',
    'gfx_test_lightset','gfx_test_cpuskin','world_lod_select_test','gfx_test_drawblock',
    'texture_test','world_cull_test','gfx_test_texlayout','light_slots_test','cache_test','block_test','ranges_test','cloud_test','mesh_runs_test','extent_test')
$common = @('-target','aarch64-linux-gnu.2.28','-O2','-UNDEBUG','-DOSK_HOST=1',
    '-Iengine','-Ishared/include','-Itests','-Itools')
Push-Location $root
try {
    foreach ($name in $names) {
        if (Test-Path -LiteralPath "tests/$name.cpp" -PathType Leaf) {
            $source = @("tests/$name.cpp")
            if ($name -eq 'world_cull_test' -or $name -eq 'mesh_runs_test') {
                $source += @("-L$engine",'-losk_world','-losk_asset','-losk_platform','-losk_core','-lpthread','-lm')
            }
            & $zig c++ -std=c++17 @common @source -o "$bin/$name"
        } else {
            $source = @("tests/$name.c")
            if ($name -eq 'extent_test') { $source = @('banana/extent_test.c','-lm') }
            if ($name -eq 'cloud_test') { $source = @('banana/cloud_test.c','-lm') }
            if ($name -eq 'ranges_test') { $source = @('banana/ranges_test.c') }
            if ($name -eq 'block_test') { $source = @('banana/block_test.c','-lm') }
            if ($name -eq 'cache_test') { $source = @('banana/cache_test.c') }
            if ($name -eq 'gfx_test_alloc') { $source += 'engine/gfx/gfx_alloc.c' }
            if ($name -eq 'gfx_test_cpuskin') { $source += 'engine/gfx/gfx_cpuskin.c' }
            if ($name -eq 'texture_test') { $source = @('banana/texture.c','banana/texture_test.c') }
            & $zig cc -std=gnu11 @common @source -o "$bin/$name"
        }
        if ($LASTEXITCODE) { throw "Test build failed: $name" }
    }
} finally { Pop-Location }
Write-Output "Built $($names.Count) synthetic tests"
if (!$Device) { return }

$opts = @('-i',$Identity,'-o','BatchMode=yes','-o','ConnectTimeout=8')
$target = & ssh @opts $Device 'set -eu; test "$(uname -m)" = aarch64; test ! -e /run/opensk-banana; test ! -e /run/peel-gpu; command -v timeout >/dev/null; mktemp -d /tmp/opensk-tests.XXXXXX'
if ($LASTEXITCODE -or @($target).Count -ne 1 -or $target -cnotmatch '^/tmp/opensk-tests\.[a-zA-Z0-9]{6}$') {
    throw 'Could not start tests. Check SSH and return the device to the BananaOS menu.'
}
$list = $names -join ' '
try {
    $sums = foreach ($name in $names) {
        (Get-FileHash -LiteralPath "$bin/$name" -Algorithm SHA256).Hash.ToLowerInvariant() + "  $name"
    }
    [IO.File]::WriteAllText("$bin/checksums", ($sums -join "`n") + "`n", [Text.Encoding]::ASCII)
    $files = @($names | ForEach-Object { "$bin/$_" }) + @("$bin/checksums")
    & scp -O -q @opts @files "${Device}:$target/"
    if ($LASTEXITCODE) { throw 'Test transfer failed' }
    & ssh @opts $Device "set -eu; cd $target; sha256sum -c checksums >/dev/null; chmod 700 $list; for t in $list; do test ! -e /run/opensk-banana; test ! -e /run/peel-gpu; echo Running `$t; timeout 90 ./`$t; done"
    if ($LASTEXITCODE) { throw 'A device test failed or was interrupted' }
    Write-Output "Passed $($names.Count) tests"
} finally {
    & ssh @opts $Device "set -eu; cd $target; rm -f $list checksums; cd /tmp; rmdir $target"
    if ($LASTEXITCODE) { Write-Warning "Check test files in $target" }
}
