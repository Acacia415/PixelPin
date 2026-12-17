$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'project-environment.ps1')

$avifHash = '2B645287340BA5A631D268B551DC2D72BD73AC33335962DD36DCDB6D8366921D'
$aomHash = '8CA0C52746174603500F0ADB6F2A215D69C9CA2AAB2ACB3CAA06FB791D8D01BF'
$buildId = "$avifHash $aomHash static size-optimized"
$install = Join-Path $repoRoot 'runtime\avif'
$ready = Join-Path $install 'swooframe-build.txt'
$library = Join-Path $install 'lib\libavif.a'
if ((Test-Path -LiteralPath $library -PathType Leaf) -and (Test-Path -LiteralPath $ready -PathType Leaf) -and
    (Get-Content -LiteralPath $ready -Raw).Trim() -eq $buildId) { return }

Invoke-SwooframeNativeEnvironment -WorkspaceRoot $repoRoot -AgentTag 'image-codecs' -Action {
    $cache = Join-Path $repoRoot 'work\toolchain-cache'
    New-Item -ItemType Directory -Force -Path $cache | Out-Null
    $sources = @(
        @{ Name='libavif-1.4.2'; Hash=$avifHash; Url='https://codeload.github.com/AOMediaCodec/libavif/tar.gz/refs/tags/v1.4.2' },
        @{ Name='libaom-3.15.1'; Hash=$aomHash; Url='https://storage.googleapis.com/aom-releases/libaom-3.15.1.tar.gz' }
    )
    foreach ($dependency in $sources) {
        $archive = Join-Path $cache "$($dependency.Name).tar.gz"
        if (-not (Test-Path -LiteralPath $archive -PathType Leaf) -or
            (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $dependency.Hash) {
            $incoming = "$archive.$PID.download"
            & curl.exe --fail --silent --show-error --location --retry-all-errors --retry 2 --output $incoming $dependency.Url
            if ($LASTEXITCODE -ne 0) { throw "Download failed for $($dependency.Name) ($LASTEXITCODE)" }
            if ((Get-FileHash -LiteralPath $incoming -Algorithm SHA256).Hash -ne $dependency.Hash) {
                throw "Source archive for $($dependency.Name) did not match its pinned SHA-256"
            }
            Move-Item -LiteralPath $incoming -Destination $archive -Force
        }
        $source = Join-Path $env:TEMP $dependency.Name
        if (-not (Test-Path -LiteralPath (Join-Path $source 'CMakeLists.txt') -PathType Leaf)) {
            & tar.exe -xf $archive -C $env:TEMP
            if ($LASTEXITCODE -ne 0) { throw "Extraction failed for $($dependency.Name) ($LASTEXITCODE)" }
        }
    }

    $avifSource = Join-Path $env:TEMP $sources[0].Name
    $aomSource = Join-Path $env:TEMP $sources[1].Name
    $build = Join-Path $env:TEMP 'static-avif'
    $compiler = (Join-Path $repoRoot 'runtime\llvm-mingw\bin') -replace '\\', '/'
    # libaom uses Perl to generate its dispatch tables. Stage Git's Perl on the build drive.
    $gitRoot = Split-Path -Parent (Split-Path -Parent (Get-Command git.exe).Source)
    $gitUsr = Join-Path $gitRoot 'usr'
    $perlRoot = Join-Path $env:TEMP 'perl'
    $perlBin = Join-Path $perlRoot 'bin'
    New-Item -ItemType Directory -Force -Path $perlBin | Out-Null
    foreach ($binary in @('perl.exe','msys-perl5*.dll','msys-2.0.dll','msys-crypt-2.dll','msys-gcc_s-seh-1.dll')) {
        Copy-Item -Path (Join-Path $gitUsr "bin\$binary") -Destination $perlBin -Force
    }
    $perlLib = Join-Path $perlRoot 'share\perl5\core_perl'
    New-Item -ItemType Directory -Force -Path $perlLib | Out-Null
    Copy-Item -Path (Join-Path $gitUsr 'share\perl5\core_perl\*') -Destination $perlLib -Recurse -Force
    $perl = Join-Path $perlBin 'perl.exe'
    $flags = @(
        '-S', $avifSource, '-B', $build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
        "-DCMAKE_C_COMPILER=$compiler/clang.exe", "-DCMAKE_CXX_COMPILER=$compiler/clang++.exe",
        "-DCMAKE_INSTALL_PREFIX=$install", '-DCMAKE_INSTALL_LIBDIR=lib', "-DPERL_EXECUTABLE=$perl",
        '-DCMAKE_C_FLAGS=-ffunction-sections -fdata-sections', '-DCMAKE_C_FLAGS_RELEASE=-Os -DNDEBUG',
        '-DBUILD_SHARED_LIBS=OFF', '-DAVIF_CODEC_AOM=LOCAL', "-DFETCHCONTENT_SOURCE_DIR_LIBAOM=$aomSource",
        '-DAVIF_LIBYUV=OFF', '-DAVIF_LIBSHARPYUV=OFF', '-DAVIF_BUILD_APPS=OFF',
        '-DAVIF_BUILD_TESTS=OFF', '-DAVIF_BUILD_EXAMPLES=OFF', '-DAOM_TARGET_CPU=generic'
    )
    $previousPerlOptions = $env:PERL5OPT
    try {
        $env:PERL5OPT = '-I' + ($perlLib -replace '\\', '/')
        & cmake.exe @flags
        if ($LASTEXITCODE -ne 0) { throw "libavif configure failed ($LASTEXITCODE)" }
        & cmake.exe --build $build --parallel ([Math]::Min(8, [Environment]::ProcessorCount))
        if ($LASTEXITCODE -ne 0) { throw "libavif compile failed ($LASTEXITCODE)" }
    } finally {
        $env:PERL5OPT = $previousPerlOptions
    }
    & cmake.exe --install $build
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $library -PathType Leaf)) {
        throw 'libavif installation incomplete'
    }
    $licenseDir = Join-Path $install 'licenses'
    New-Item -ItemType Directory -Force -Path $licenseDir | Out-Null
    Copy-Item -LiteralPath (Join-Path $avifSource 'LICENSE') -Destination (Join-Path $licenseDir 'libavif-LICENSE.txt')
    Copy-Item -LiteralPath (Join-Path $aomSource 'LICENSE') -Destination (Join-Path $licenseDir 'libaom-LICENSE.txt')
    Copy-Item -LiteralPath (Join-Path $aomSource 'PATENTS') -Destination (Join-Path $licenseDir 'libaom-PATENTS.txt')
    Set-Content -LiteralPath $ready -Value $buildId -Encoding ascii
}
