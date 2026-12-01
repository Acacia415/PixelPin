param([Parameter(ValueFromRemainingArguments = $true)][string[]]$AppArguments)
$ErrorActionPreference = 'Stop'
$taskPython = Join-Path $PSScriptRoot '.venv\Scripts\python.exe'
if (-not (Test-Path -LiteralPath $taskPython)) {
    throw 'Missing runtime. Run .\setup.ps1 first.'
}
. (Join-Path $PSScriptRoot 'project-environment.ps1')
Invoke-PixelPinEnvironment -RuntimeRoot $PSScriptRoot -Action {
    Push-Location $PSScriptRoot
    try {
        & $taskPython (Join-Path $PSScriptRoot 'main.py') @AppArguments
        $script:taskAppExitCode = $LASTEXITCODE
    } finally {
        Pop-Location
    }
}
exit $taskAppExitCode
