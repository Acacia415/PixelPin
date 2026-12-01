param([string]$PythonPath = '')
$ErrorActionPreference = 'Stop'
$taskBundledPython = Join-Path $PSScriptRoot 'runtime\python\python.exe'
$taskRuntime = $PSScriptRoot
if (-not $PythonPath) {
    if (Test-Path -LiteralPath $taskBundledPython) {
        $PythonPath = $taskBundledPython
    } else {
        $sysPython = Get-Command python -ErrorAction SilentlyContinue
        if ($sysPython) { $PythonPath = $sysPython.Source }
    }
}
$taskVenvPython = Join-Path $taskRuntime '.venv\Scripts\python.exe'
. (Join-Path $PSScriptRoot 'project-environment.ps1')
Invoke-PixelPinEnvironment -RuntimeRoot $taskRuntime -Action {
    if (-not (Test-Path -LiteralPath $taskVenvPython)) {
        if (-not $PythonPath -or -not (Test-Path -LiteralPath $PythonPath)) {
            throw 'Specify a Python 3.12+ executable: .\setup.ps1 -PythonPath C:\Python312\python.exe'
        }
        & $PythonPath -m venv (Join-Path $taskRuntime '.venv')
        if ($LASTEXITCODE -ne 0) { throw 'Creating the virtual environment failed.' }
    }
    $taskWheelDirectory = Join-Path $PSScriptRoot 'offline\wheels'
    $taskLockedRequirements = Join-Path $PSScriptRoot 'requirements.lock.txt'
    if ((Test-Path -LiteralPath $taskWheelDirectory) -and (Test-Path -LiteralPath $taskLockedRequirements)) {
        & $taskVenvPython -m pip install --no-index --find-links $taskWheelDirectory --no-cache-dir -r $taskLockedRequirements
    } else {
        & $taskVenvPython -m pip install --cache-dir (Join-Path $taskRuntime 'work\pip-cache') -r (Join-Path $PSScriptRoot 'requirements.txt')
    }
    if ($LASTEXITCODE -ne 0) { throw 'Installing dependencies failed.' }
}
Write-Output 'Ready. Run .\run.ps1'
