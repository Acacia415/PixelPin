param(
    [ValidateSet('Debug', 'Release', 'RelWithDebInfo')]
    [string]$Config = 'Release',
    [string]$BuildDir = '',
    [ValidateSet('AUTO', 'ON', 'OFF')]
    [string]$UseFakeCore = 'AUTO',
    [switch]$EnableAsan,
    [switch]$Clean,
    [string]$Target = ''
)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'project-environment.ps1')

$leaf = Split-Path -Leaf $repoRoot
$agentTag = if ($leaf -match 'codex$') { 'codex' } elseif ($leaf -match 'agy$') { 'agy' } else { 'shared' }

if (-not (Test-Path -LiteralPath (Join-Path $repoRoot 'runtime\cmake\bin\cmake.exe'))) {
    Write-Host '[toolchain] Portable toolchain not found under runtime\; running bootstrap-toolchain.ps1...'
    & (Join-Path $PSScriptRoot 'bootstrap-toolchain.ps1')
}

if ($UseFakeCore -ne 'ON' -and (Test-Path -LiteralPath (Join-Path $repoRoot 'src\core\annotations\CMakeLists.txt'))) {
    & (Join-Path $PSScriptRoot 'prepare-opencv.ps1')
}
if ($UseFakeCore -ne 'ON' -and (Test-Path -LiteralPath (Join-Path $repoRoot 'src\core\capture\CMakeLists.txt'))) {
    & (Join-Path $PSScriptRoot 'prepare-avif.ps1')
}

if (-not $BuildDir) {
    $BuildDir = Join-Path $repoRoot ("build-" + $Config.ToLowerInvariant())
}

Invoke-PixelPinNativeEnvironment -WorkspaceRoot $repoRoot -AgentTag $agentTag -Action {
    if ($Clean -and (Test-Path -LiteralPath $BuildDir)) {
        Remove-Item -LiteralPath $BuildDir -Recurse -Force
    }
    $cmakeExe = Join-Path $repoRoot 'runtime\cmake\bin\cmake.exe'
    $ninjaExe = Join-Path $repoRoot 'runtime\ninja\ninja.exe'
    $cCompiler = (Join-Path $repoRoot 'runtime\llvm-mingw\bin\clang.exe') -replace '\\', '/'
    $cxxCompiler = (Join-Path $repoRoot 'runtime\llvm-mingw\bin\clang++.exe') -replace '\\', '/'
    $rcCompiler = (Join-Path $repoRoot 'runtime\llvm-mingw\bin\llvm-windres.exe') -replace '\\', '/'
    $qtPrefix = (Join-Path $repoRoot 'runtime\qt6') -replace '\\', '/'
    $ortPrefix = (Join-Path $repoRoot 'runtime\onnxruntime') -replace '\\', '/'
    $asanFlag = if ($EnableAsan) { 'ON' } else { 'OFF' }

    $cfgArgs = @(
        '-S', $repoRoot,
        '-B', $BuildDir,
        '-G', 'Ninja',
        "-DCMAKE_MAKE_PROGRAM=$($ninjaExe -replace '\\', '/')",
        "-DCMAKE_BUILD_TYPE=$Config",
        "-DCMAKE_C_COMPILER=$cCompiler",
        "-DCMAKE_CXX_COMPILER=$cxxCompiler",
        "-DCMAKE_RC_COMPILER=$rcCompiler",
        "-DCMAKE_PREFIX_PATH=$qtPrefix;$ortPrefix",
        "-DPIXELPIN_USE_FAKE_CORE=$UseFakeCore",
        "-DPIXELPIN_ENABLE_ASAN=$asanFlag",
        '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON'
    )
    & $cmakeExe @cfgArgs
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)" }

    $buildArgs = @('--build', $BuildDir, '--parallel')
    if ($Target) {
        $buildArgs += @('--target', $Target)
    }
    & $cmakeExe @buildArgs
    if ($LASTEXITCODE -ne 0) { throw "CMake build failed ($LASTEXITCODE)" }
}
