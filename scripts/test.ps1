param(
    [ValidateSet('Debug', 'Release', 'RelWithDebInfo')]
    [string]$Config = 'Release',
    [string]$BuildDir = '',
    [string]$Label = '',
    [string]$Filter = '',
    [switch]$NoBuild
)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'project-environment.ps1')

$leaf = Split-Path -Leaf $repoRoot
$agentTag = if ($leaf -match 'codex$') { 'codex' } elseif ($leaf -match 'agy$') { 'agy' } else { 'shared' }

if (-not $BuildDir) {
    $BuildDir = Join-Path $repoRoot ("build-" + $Config.ToLowerInvariant())
}

if (-not $NoBuild) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Config $Config -BuildDir $BuildDir
}

Invoke-SwooframeNativeEnvironment -WorkspaceRoot $repoRoot -AgentTag $agentTag -Extra @{
    QT_QPA_PLATFORM         = 'offscreen'
    QT_LOGGING_TO_CONSOLE   = '1'
    QT_FORCE_STDERR_LOGGING = '1'
} -Action {
    $ctestExe = Join-Path $repoRoot 'runtime\cmake\bin\ctest.exe'
    $ctestArgs = @('--test-dir', $BuildDir, '--output-on-failure')
    if ($Label) {
        $ctestArgs += @('-L', $Label)
    }
    if ($Filter) {
        $ctestArgs += @('-R', $Filter)
    }
    & $ctestExe @ctestArgs
    if ($LASTEXITCODE -ne 0) {
        throw "CTest failed ($LASTEXITCODE)"
    }
}
