# Scope project storage to child processes; restore the caller's environment afterwards.
function Invoke-PixelPinEnvironment {
    param(
        [Parameter(Mandatory = $true)][string]$RuntimeRoot,
        [Parameter(Mandatory = $true)][scriptblock]$Action,
        [hashtable]$Extra = @{}
    )
    $taskWork = Join-Path $RuntimeRoot 'work'
    $taskData = if ($env:PIXELPIN_DATA_DIR) { $env:PIXELPIN_DATA_DIR } else { Join-Path $RuntimeRoot 'data' }
    $taskEnvironment = @{
        TEMP = Join-Path $taskWork 'temp'
        TMP = Join-Path $taskWork 'temp'
        PIP_CACHE_DIR = Join-Path $taskWork 'pip-cache'
        XDG_CACHE_HOME = Join-Path $taskWork 'cache'
        XDG_CONFIG_HOME = Join-Path $taskData 'config'
        XDG_DATA_HOME = $taskData
        QML_DISK_CACHE_PATH = Join-Path $taskWork 'qml-cache'
        PIXELPIN_DATA_DIR = $taskData
        PYTHONUTF8 = '1'
        PIP_DISABLE_PIP_VERSION_CHECK = '1'
    }
    foreach ($taskName in $Extra.Keys) { $taskEnvironment[$taskName] = $Extra[$taskName] }
    $forbidCDrive = -not ([IO.Path]::GetFullPath($RuntimeRoot)).StartsWith('C:\', [StringComparison]::OrdinalIgnoreCase)
    foreach ($taskName in @('TEMP', 'TMP', 'PIP_CACHE_DIR', 'XDG_CACHE_HOME', 'XDG_CONFIG_HOME', 'XDG_DATA_HOME', 'QML_DISK_CACHE_PATH', 'PIXELPIN_DATA_DIR')) {
        $taskPath = [IO.Path]::GetFullPath($taskEnvironment[$taskName])
        if ($forbidCDrive -and $taskPath.StartsWith('C:\', [StringComparison]::OrdinalIgnoreCase)) {
            throw "Project data must stay off C: $taskName=$taskPath"
        }
        New-Item -ItemType Directory -Force -Path $taskPath | Out-Null
        $taskEnvironment[$taskName] = $taskPath
    }
    $taskPrevious = @{}
    try {
        foreach ($taskName in $taskEnvironment.Keys) {
            $taskPrevious[$taskName] = [Environment]::GetEnvironmentVariable($taskName, 'Process')
            [Environment]::SetEnvironmentVariable($taskName, $taskEnvironment[$taskName], 'Process')
        }
        & $Action
    } finally {
        foreach ($taskName in $taskPrevious.Keys) {
            if ($null -eq $taskPrevious[$taskName]) {
                Remove-Item -LiteralPath "Env:$taskName" -ErrorAction SilentlyContinue
            } else {
                [Environment]::SetEnvironmentVariable($taskName, $taskPrevious[$taskName], 'Process')
            }
        }
    }
}
