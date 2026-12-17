param(
    [switch]$Force
)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'project-environment.ps1')

function Get-SystemProxyExtra {
    if ($env:HTTPS_PROXY -or $env:HTTP_PROXY) { return @{} }
    $ie = Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Internet Settings' -ErrorAction SilentlyContinue
    if ($ie -and $ie.ProxyEnable -eq 1 -and $ie.ProxyServer) {
        $srv = [string]$ie.ProxyServer
        if ($srv -match 'https?=([^;]+)') { $srv = $Matches[1] }
        if ($srv -notmatch '^https?://') { $srv = "http://$srv" }
        return @{ HTTP_PROXY = $srv; HTTPS_PROXY = $srv }
    }
    return @{}
}

function Invoke-CachedDownload([string]$Url, [string]$DestFile, [string]$ExpectedSha256 = '') {
    if ((-not $Force) -and (Test-Path -LiteralPath $DestFile) -and ((Get-Item -LiteralPath $DestFile).Length -gt 1024) -and
        (!$ExpectedSha256 -or (Get-FileHash -LiteralPath $DestFile -Algorithm SHA256).Hash -eq $ExpectedSha256)) {
        Write-Host "[cache] Reusing $(Split-Path -Leaf $DestFile)"
        return
    }
    $tmpFile = "$DestFile.part"
    if (Test-Path -LiteralPath $tmpFile) { Remove-Item -LiteralPath $tmpFile -Force }
    Write-Host "[download] $Url"
    $curlArgs = @('-fSL', '--retry', '3', '--retry-delay', '2', '-o', $tmpFile, $Url)
    & curl.exe @curlArgs
    if ($LASTEXITCODE -ne 0) {
        throw "Download failed ($LASTEXITCODE): $Url"
    }
    if ($ExpectedSha256 -and (Get-FileHash -LiteralPath $tmpFile -Algorithm SHA256).Hash -ne $ExpectedSha256) {
        throw "Download checksum mismatch: $Url"
    }
    Move-Item -LiteralPath $tmpFile -Destination $DestFile -Force
}

function Expand-FlattenedArchive([string]$ArchivePath, [string]$TargetDir) {
    $stageDir = Join-Path $env:TEMP ("extract-" + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Force -Path $stageDir | Out-Null
    try {
        & tar.exe -xf $ArchivePath -C $stageDir
        if ($LASTEXITCODE -ne 0) {
            throw "Extraction failed ($LASTEXITCODE): $ArchivePath"
        }
        if (Test-Path -LiteralPath $TargetDir) {
            Remove-Item -LiteralPath $TargetDir -Recurse -Force
        }
        $entries = @(Get-ChildItem -LiteralPath $stageDir -Force)
        if ($entries.Count -eq 1 -and $entries[0].PSIsContainer) {
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $TargetDir) | Out-Null
            Move-Item -LiteralPath $entries[0].FullName -Destination $TargetDir
        } else {
            New-Item -ItemType Directory -Force -Path $TargetDir | Out-Null
            foreach ($item in $entries) {
                Move-Item -LiteralPath $item.FullName -Destination (Join-Path $TargetDir $item.Name)
            }
        }
    } finally {
        if (Test-Path -LiteralPath $stageDir) {
            Remove-Item -LiteralPath $stageDir -Recurse -Force
        }
    }
}

$proxyExtra = Get-SystemProxyExtra
Invoke-SwooframeNativeEnvironment -WorkspaceRoot $repoRoot -AgentTag 'bootstrap' -Extra $proxyExtra -Action {
    $runtimeRoot = Join-Path $repoRoot 'runtime'
    $cacheDir = Join-Path $repoRoot 'work\toolchain-cache'
    New-Item -ItemType Directory -Force -Path $runtimeRoot, $cacheDir | Out-Null

    # 1. CMake 3.31+ portable
    $cmakeDir = Join-Path $runtimeRoot 'cmake'
    if ($Force -or -not (Test-Path -LiteralPath (Join-Path $cmakeDir 'bin\cmake.exe'))) {
        $cmakeZip = Join-Path $cacheDir 'cmake-3.31.6-windows-x86_64.zip'
        Invoke-CachedDownload 'https://github.com/Kitware/CMake/releases/download/v3.31.6/cmake-3.31.6-windows-x86_64.zip' $cmakeZip
        Expand-FlattenedArchive $cmakeZip $cmakeDir
    }

    # 2. Ninja 1.12+ portable
    $ninjaDir = Join-Path $runtimeRoot 'ninja'
    if ($Force -or -not (Test-Path -LiteralPath (Join-Path $ninjaDir 'ninja.exe'))) {
        $ninjaZip = Join-Path $cacheDir 'ninja-v1.13.2-win.zip'
        Invoke-CachedDownload 'https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip' $ninjaZip
        Expand-FlattenedArchive $ninjaZip $ninjaDir
    }

    # 3. LLVM-MinGW (Clang 19+ UCRT x86_64)
    $llvmDir = Join-Path $runtimeRoot 'llvm-mingw'
    if ($Force -or -not (Test-Path -LiteralPath (Join-Path $llvmDir 'bin\clang++.exe'))) {
        $llvmZip = Join-Path $cacheDir 'llvm-mingw-20261202-ucrt-x86_64.zip'
        Invoke-CachedDownload 'https://github.com/mstorsjo/llvm-mingw/releases/download/20261202/llvm-mingw-20261202-ucrt-x86_64.zip' $llvmZip
        Expand-FlattenedArchive $llvmZip $llvmDir
    }

    # 4. Match the Qt version of Python Swooframe using the official LLVM-MinGW archives.
    $qtDir = Get-SwooframeQtRoot $repoRoot
    $qtConfig = Join-Path $qtDir 'lib\cmake\Qt6\Qt6Config.cmake'
    if ($Force -or !(Test-Path -LiteralPath $qtConfig)) {
        $qtRepository = 'https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_6120/qt6_6120_llvm_mingw/qt.qt6.6120.win64_llvm_mingw'
        $qtArchives = [ordered]@{
            '6.12.0-0-202609280346qtbase-Windows-Windows_11_24H2-Clang-Windows-Windows_11_24H2-X86_64.7z' = '391AA3976B33577F4F953958D58C5112AAD1C2C760039C49DC178CB0BD1A7DB6'
            '6.12.0-0-202609280346qtsvg-Windows-Windows_11_24H2-Clang-Windows-Windows_11_24H2-X86_64.7z' = 'F1905D2EF9B204BBF265ADCBBB956E5A79A4436822427F6A98F239AB2D0676CE'
            '6.12.0-0-202609280346d3dcompiler_47-x64.7z' = 'ABFE7C3CF81975FBC6F82766491D37AAD4532F63A94BE804FC12830BAAC5F56A'
        }
        $qtStage = Join-Path (Resolve-Path -LiteralPath $env:TEMP).Path ("qt-stage-" + [guid]::NewGuid().ToString('N'))
        $extractedQt = Join-Path $qtStage 'extracted'
        $previousQt = Join-Path $qtStage 'previous'
        New-Item -ItemType Directory -Path $extractedQt -Force | Out-Null
        try {
            Push-Location $extractedQt
            try {
                foreach ($archive in $qtArchives.GetEnumerator()) {
                    $cachePath = Join-Path $cacheDir $archive.Key
                    Invoke-CachedDownload "$qtRepository/$($archive.Key)" $cachePath $archive.Value
                    & (Join-Path $cmakeDir 'bin\cmake.exe') -E tar xf $cachePath
                    if ($LASTEXITCODE -ne 0) { throw "Qt archive extraction failed: $cachePath" }
                }
            } finally {
                Pop-Location
            }
            if (!(Test-Path -LiteralPath (Join-Path $extractedQt 'lib\cmake\Qt6\Qt6Config.cmake'))) {
                throw "Extracted Qt configuration is missing from $extractedQt"
            }
            [IO.File]::WriteAllText((Join-Path $extractedQt 'bin\qt.conf'), "[Paths]`r`nPrefix = ..`r`n", [Text.UTF8Encoding]::new($false))
            if ((Test-Path -LiteralPath $qtDir) -and ($Force -or !(Test-Path -LiteralPath $qtConfig))) {
                [IO.Directory]::Move($qtDir, $previousQt)
            }
            try {
                [IO.Directory]::Move($extractedQt, $qtDir)
            } catch {
                if ((Test-Path -LiteralPath $previousQt) -and !(Test-Path -LiteralPath $qtDir)) {
                    [IO.Directory]::Move($previousQt, $qtDir)
                    throw
                }
                if ($Force -or !(Test-Path -LiteralPath $qtConfig) -or (Test-Path -LiteralPath $previousQt)) {
                    throw
                }
            }
        } finally {
            if ((Test-Path -LiteralPath $qtDir) -or !(Test-Path -LiteralPath $previousQt)) {
                Remove-Item -LiteralPath $qtStage -Recurse -Force
            }
        }
    }

    # 5. ONNX Runtime C/C++ Win-x64
    $ortDir = Join-Path $runtimeRoot 'onnxruntime'
    if ($Force -or -not (Test-Path -LiteralPath (Join-Path $ortDir 'include\onnxruntime_cxx_api.h'))) {
        $ortZip = Join-Path $cacheDir 'onnxruntime-win-x64-1.32.0.zip'
        Invoke-CachedDownload 'https://github.com/microsoft/onnxruntime/releases/download/v1.32.0/onnxruntime-win-x64-1.32.0.zip' $ortZip
        Expand-FlattenedArchive $ortZip $ortDir
    }

    # Optional read-only model directory link from sibling baseline repo if present
    $siblingPixPin = Join-Path (Split-Path -Parent $repoRoot) 'PixPin'
    $modelsLink = Join-Path $runtimeRoot 'models'
    if ((Test-Path -LiteralPath $siblingPixPin) -and (-not (Test-Path -LiteralPath $modelsLink))) {
        $onnxSample = Get-ChildItem -LiteralPath $siblingPixPin -Recurse -Filter '*PP-OCR*.onnx' -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($onnxSample) {
            New-Item -ItemType Junction -Path $modelsLink -Target $onnxSample.DirectoryName | Out-Null
            Write-Host "[models] Linked PP-OCR ONNX directory -> $($onnxSample.DirectoryName)"
        }
    }

    # 6. GoogleTest v1.18.0
    $gtestDir = Join-Path $runtimeRoot 'googletest'
    if ($Force -or -not (Test-Path -LiteralPath (Join-Path $gtestDir 'CMakeLists.txt'))) {
        $gtestZip = Join-Path $cacheDir 'googletest-v1.18.0.zip'
        Invoke-CachedDownload 'https://github.com/google/googletest/archive/refs/tags/v1.18.0.zip' $gtestZip
        Expand-FlattenedArchive $gtestZip $gtestDir
    }

    Write-Host "`n=== Portable D-Drive Toolchain Ready ==="
    & (Join-Path $cmakeDir 'bin\cmake.exe') --version | Select-Object -First 1
    Write-Host ("Ninja: " + (& (Join-Path $ninjaDir 'ninja.exe') --version))
    & (Join-Path $llvmDir 'bin\clang++.exe') --version | Select-Object -First 1
    Write-Host "Qt6 CMake: $(Join-Path $qtDir 'lib\cmake\Qt6\Qt6Config.cmake')"
    Write-Host "ONNX Runtime: $(Join-Path $ortDir 'include\onnxruntime_cxx_api.h')"
    Write-Host "GoogleTest: $(Join-Path $gtestDir 'CMakeLists.txt')"
}
