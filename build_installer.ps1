param(
    [string]$Version = '1.0.0',
    [switch]$SkipPyInstaller
)
$ErrorActionPreference = 'Stop'
$repoRoot = $PSScriptRoot
. (Join-Path $repoRoot 'project-environment.ps1')

$venvPython = Join-Path $repoRoot '.venv\Scripts\python.exe'
if (-not (Test-Path -LiteralPath $venvPython)) {
    throw 'Virtual environment missing. Run .\setup.ps1 first.'
}

function Resolve-MakeNsis {
    $cmd = Get-Command makensis -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($candidate in @(
        (Join-Path $repoRoot 'work\tools\nsis\nsis-3.11\makensis.exe'),
        'C:\Program Files (x86)\NSIS\makensis.exe',
        'D:\Program Files (x86)\NSIS\makensis.exe'
    )) {
        if (Test-Path -LiteralPath $candidate) { return $candidate }
    }
    $localNsisDir = Join-Path $repoRoot 'work\tools\nsis'
    New-Item -ItemType Directory -Force -Path $localNsisDir | Out-Null
    $zipPath = Join-Path $repoRoot 'work\tools\nsis-3.11.zip'
    Write-Host 'Downloading portable NSIS 3.11...'
    & curl.exe -fL 'https://downloads.sourceforge.net/project/nsis/NSIS%203/3.11/nsis-3.11.zip' -o $zipPath
    if ($LASTEXITCODE -ne 0) { throw 'Failed to download portable NSIS.' }
    Expand-Archive -LiteralPath $zipPath -DestinationPath $localNsisDir -Force
    $found = Get-ChildItem -Path $localNsisDir -Recurse -Filter 'makensis.exe' | Select-Object -First 1
    if (-not $found) { throw 'makensis.exe not found after extraction.' }
    return $found.FullName
}

$pyiCache = Join-Path $repoRoot 'work\pyinstaller-cache'
New-Item -ItemType Directory -Force -Path $pyiCache | Out-Null

Invoke-PixelPinEnvironment -RuntimeRoot $repoRoot -Extra @{ PYINSTALLER_CONFIG_DIR = $pyiCache } -Action {
    Push-Location $repoRoot
    try {
        # Verify custom application icon exists
        $appIconPath = Join-Path $repoRoot 'ui\icons\pixelpin.ico'
        if (-not (Test-Path -LiteralPath $appIconPath)) {
            throw "Application icon missing: $appIconPath"
        }

        # Ensure PyInstaller is installed in .venv
        & $venvPython -c "import importlib.util, sys; sys.exit(0 if importlib.util.find_spec('PyInstaller') else 1)"
        if ($LASTEXITCODE -ne 0) {
            Write-Host 'Installing PyInstaller into .venv...'
            & $venvPython -m pip install --cache-dir (Join-Path $repoRoot 'work\pip-cache') pyinstaller
            if ($LASTEXITCODE -ne 0) { throw 'Installing PyInstaller failed.' }
        }

        $distRoot = Join-Path $repoRoot 'dist'
        $buildRoot = Join-Path $repoRoot 'build\pyinstaller'
        New-Item -ItemType Directory -Force -Path $distRoot, $buildRoot | Out-Null

        if (-not $SkipPyInstaller) {
            Write-Host 'Building PixelPin application bundle with PyInstaller...'
            & $venvPython -m PyInstaller --noconfirm --clean `
                --distpath $distRoot `
                --workpath $buildRoot `
                (Join-Path $repoRoot 'packaging\pixelpin.spec')
            if ($LASTEXITCODE -ne 0) { throw 'PyInstaller build failed.' }
        }

        $makensis = Resolve-MakeNsis
        $installerOut = Join-Path $distRoot "PixelPin-Setup-$Version-x64.exe"
        Write-Host "Building Windows Setup Installer with NSIS: $installerOut"
        & $makensis `
            '/INPUTCHARSET' 'UTF8' `
            "/DAPP_VERSION=$Version" `
            "/DDIST_SOURCE_DIR=$(Join-Path $distRoot 'PixelPin')" `
            "/DOUTPUT_INSTALLER=$installerOut" `
            (Join-Path $repoRoot 'packaging\installer.nsi')
        if ($LASTEXITCODE -ne 0) { throw 'NSIS installer compilation failed.' }

        $info = Get-Item -LiteralPath $installerOut
        $mb = [Math]::Round($info.Length / 1MB, 2)
        Write-Host "SUCCESS: Built $($info.FullName) ($mb MB)"
    } finally {
        Pop-Location
    }
}
