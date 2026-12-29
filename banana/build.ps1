[CmdletBinding()]
param(
    [string]$Sdk = $(if ($env:OSK_SDK) { $env:OSK_SDK } else { "$PSScriptRoot/../../rgds-sdk" }),
    [string]$Glslang = $env:GLSLANG,
    [ValidateRange(1,32)][int]$Jobs = 6,
    [switch]$Fresh
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/..").Path
$build = "$root/build/banana"
$oldPath = $env:PATH
$oldSdk = $env:OSK_SDK
try {
    $env:OSK_SDK = (Resolve-Path -LiteralPath $Sdk).Path
    foreach ($file in 'ziglang/zig.exe','sysroot/include/vulkan/vulkan.h','sysroot/include/SDL2/SDL.h',
                      'sysroot/include/xf86drm.h','sysroot/lib/libSDL2.so','sysroot/lib/libdrm.so','sysroot/lib/libvulkan.so') {
        if (!(Test-Path -LiteralPath "$env:OSK_SDK/$file" -PathType Leaf)) { throw "Missing SDK file $file" }
    }
    $env:PATH = "$env:OSK_SDK/tools/cmake/data/bin;$env:OSK_SDK/tools/bin;$root/local/tools;$env:PATH"
    $null = Get-Command cmake.exe,ninja.exe -ErrorAction Stop
    if (!$Glslang) {
        $g = Get-Command glslang.exe,glslangValidator.exe -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($g) { $Glslang = $g.Source }
    }
    if (!$Glslang) { throw 'Specify -Glslang or put glslang.exe in local/tools or PATH.' }
    $Glslang = (Resolve-Path -LiteralPath $Glslang).Path
    $config = @('-S',$root,'-B',$build,'-G','Ninja',"-DCMAKE_TOOLCHAIN_FILE=$PSScriptRoot/zig.cmake",
                "-DGLSLANG:FILEPATH=$Glslang",'-DOSK_BANANA=ON','-DCMAKE_BUILD_TYPE=Release')
    if ($Fresh) { $config += '--fresh' }
    & cmake.exe @config
    if ($LASTEXITCODE) { throw 'CMake configuration failed' }
    & cmake.exe --build $build --target opensk --parallel $Jobs
    if ($LASTEXITCODE) { throw 'OpenSK build failed' }
    & "$env:OSK_SDK/ziglang/zig.exe" objcopy --strip-debug "$build/banana/opensk" "$root/build/opensk"
    if ($LASTEXITCODE) { throw 'objcopy failed' }
} finally {
    $env:PATH = $oldPath
    $env:OSK_SDK = $oldSdk
}
