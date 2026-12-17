# D-drive sandbox environment helper for Swooframe-Native (zero C-drive temp/cache pollution)
$ErrorActionPreference = 'Stop'

function Get-SwooframeQtRoot([string]$WorkspaceRoot) {
    Join-Path $WorkspaceRoot 'runtime\qt6-6.12.0'
}

function Invoke-SwooframeNativeEnvironment {
    param(
        [string]$WorkspaceRoot = (Split-Path -Parent $PSScriptRoot),
        [string]$AgentTag = 'shared',
        [hashtable]$Extra = @{},
        [Parameter(Mandatory = $true)][scriptblock]$Action
    )
    $resolvedRoot = [IO.Path]::GetFullPath($WorkspaceRoot)
    $tempRoot = Join-Path $resolvedRoot "work\temp-$AgentTag"
    $vcpkgCache = Join-Path $resolvedRoot "work\vcpkg-cache"
    $cmakeCache = Join-Path $resolvedRoot "work\cmake-cache"
    $testDataDir = Join-Path $tempRoot "test-data"
    foreach ($dir in @($tempRoot, $vcpkgCache, $cmakeCache, $testDataDir)) {
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
    }

    $saved = @{}
    $overrides = @{
        TEMP                      = $tempRoot
        TMP                       = $tempRoot
        TMPDIR                    = $tempRoot
        VCPKG_DEFAULT_BINARY_CACHE = $vcpkgCache
        SWOOFRAME_DATA_DIR         = $testDataDir
    }
    if ($resolvedRoot.StartsWith('D:\', [StringComparison]::OrdinalIgnoreCase)) {
        $overrides['SWOOFRAME_ENFORCE_DRIVE'] = 'D:'
    }
    $qtRoot = Get-SwooframeQtRoot $resolvedRoot
    $qtPluginsDir = Join-Path $qtRoot 'plugins'
    if (Test-Path -LiteralPath $qtPluginsDir) {
        $overrides['QT_PLUGIN_PATH'] = $qtPluginsDir
    }
    foreach ($k in $Extra.Keys) {
        $overrides[$k] = $Extra[$k]
    }

    # Prepend portable D-drive toolchain paths if installed under runtime\
    $toolBins = @(
        (Join-Path $resolvedRoot 'runtime\cmake\bin'),
        (Join-Path $resolvedRoot 'runtime\ninja'),
        (Join-Path $resolvedRoot 'runtime\llvm-mingw\bin'),
        (Join-Path $qtRoot 'bin'),
        (Join-Path $resolvedRoot 'runtime\onnxruntime\lib'),
        (Join-Path $resolvedRoot 'runtime\opencv\x64\bin')
    ) | Where-Object { Test-Path -LiteralPath $_ }
    if ($toolBins.Count -gt 0) {
        $overrides['PATH'] = (($toolBins -join ';') + ';' + $env:PATH)
    }

    foreach ($entry in $overrides.GetEnumerator()) {
        $saved[$entry.Key] = [Environment]::GetEnvironmentVariable($entry.Key, 'Process')
        [Environment]::SetEnvironmentVariable($entry.Key, [string]$entry.Value, 'Process')
    }
    try {
        & $Action
    } finally {
        foreach ($entry in $saved.GetEnumerator()) {
            [Environment]::SetEnvironmentVariable($entry.Key, $entry.Value, 'Process')
        }
    }
}
