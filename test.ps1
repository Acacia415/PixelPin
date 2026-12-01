param([Parameter(ValueFromRemainingArguments = $true)][string[]]$TestArguments)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'project-environment.ps1')
$taskPython = Join-Path $PSScriptRoot '.venv\Scripts\python.exe'
if (-not (Test-Path -LiteralPath $taskPython)) { throw 'Run .\setup.ps1 first.' }
if (-not $TestArguments) { $TestArguments = @('discover', '-s', 'tests', '-v') }
$taskExtra = @{ QT_QPA_PLATFORM = 'offscreen' }
if (([IO.Path]::GetFullPath($PSScriptRoot)).StartsWith('D:\', [StringComparison]::OrdinalIgnoreCase)) {
    $taskExtra['PIXELPIN_ENFORCE_DRIVE'] = 'D:'
}
Invoke-PixelPinEnvironment -RuntimeRoot $PSScriptRoot -Extra $taskExtra -Action {
    Push-Location $PSScriptRoot
    try {
        & $taskPython -m unittest @TestArguments
        $script:taskTestExitCode = $LASTEXITCODE
    } finally {
        Pop-Location
    }
}
exit $taskTestExitCode
