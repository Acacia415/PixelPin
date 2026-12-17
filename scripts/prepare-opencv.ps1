$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'project-environment.ps1')

$commit = 'e4f78fbcf1a773fbed69e14500e8b734963eb585'
$archiveHash = '9F8A6CDD7DE86CD2EC48BB45E34E2347E8C5AD6E56F264003DE69542838FD33E'
$install = Join-Path $repoRoot 'runtime\opencv'
$ready = Join-Path $install 'swooframe-build.txt'
$configuration = Join-Path $install 'x64\mingw\staticlib\OpenCVModules.cmake'
$buildId = "$archiveHash core,imgproc,photo,imgcodecs webp,tiff relative-paths-c-cxx"
$codecLibrary = Join-Path $install 'x64\mingw\staticlib\libopencv_imgcodecs510.a'
if ((Test-Path -LiteralPath $codecLibrary -PathType Leaf) -and (Test-Path -LiteralPath $configuration -PathType Leaf) -and (Test-Path -LiteralPath $ready -PathType Leaf) -and
    (Get-Content -LiteralPath $ready -Raw).Trim() -eq $buildId) { return }

Invoke-SwooframeNativeEnvironment -WorkspaceRoot $repoRoot -AgentTag 'opencv' -Action {
    $cache = Join-Path $repoRoot 'work\toolchain-cache'
    New-Item -ItemType Directory -Force -Path $cache | Out-Null
    $archive = Join-Path $cache "opencv-$commit.tar.gz"
    if (-not (Test-Path -LiteralPath $archive -PathType Leaf) -or
        (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $archiveHash) {
        $incoming = "$archive.$PID.download"
        & curl.exe --fail --silent --show-error --location --retry 2 --output $incoming "https://codeload.github.com/opencv/opencv/tar.gz/$commit"
        if ($LASTEXITCODE -ne 0) { throw "OpenCV 5.1.0 download failed ($LASTEXITCODE)" }
        if ((Get-FileHash -LiteralPath $incoming -Algorithm SHA256).Hash -ne $archiveHash) {
            throw 'OpenCV 5.1.0 source archive did not match its pinned SHA-256'
        }
        Move-Item -LiteralPath $incoming -Destination $archive -Force
    }

    $source = Join-Path $env:TEMP "opencv-$commit"
    if (-not (Test-Path -LiteralPath (Join-Path $source 'CMakeLists.txt') -PathType Leaf)) {
        & tar.exe -xf $archive -C $env:TEMP
        if ($LASTEXITCODE -ne 0) { throw "OpenCV 5.1.0 extraction failed ($LASTEXITCODE)" }
    }
    $build = Join-Path $env:TEMP 'build'
    $compiler = (Join-Path $repoRoot 'runtime\llvm-mingw\bin') -replace '\\', '/'
    $prefix = $repoRoot.Replace('\', '/')
    $flags = @(
        '-S', $source, '-B', $build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
        "-DCMAKE_C_COMPILER=$compiler/clang.exe", "-DCMAKE_CXX_COMPILER=$compiler/clang++.exe",
        "-DCMAKE_INSTALL_PREFIX=$install", "-DCMAKE_C_FLAGS=`"-ffile-prefix-map=$prefix=.`"",
        "-DCMAKE_CXX_FLAGS=-ffunction-sections -fdata-sections `"-ffile-prefix-map=$prefix=.`"",
        '-DBUILD_LIST=core,imgproc,photo,imgcodecs', '-DBUILD_opencv_imgcodecs=ON', '-DBUILD_SHARED_LIBS=OFF', '-DBUILD_TESTS=OFF',
        '-DBUILD_PERF_TESTS=OFF', '-DBUILD_DOCS=OFF', '-DBUILD_EXAMPLES=OFF', '-DBUILD_opencv_apps=OFF',
        '-DBUILD_JAVA=OFF', '-DBUILD_opencv_python2=OFF', '-DBUILD_opencv_python3=OFF',
        '-DWITH_IPP=OFF', '-DWITH_ITT=OFF', '-DWITH_OPENCL=OFF', '-DWITH_OPENVX=OFF', '-DWITH_CUDA=OFF',
        '-DWITH_PROTOBUF=OFF', '-DWITH_EIGEN=OFF', '-DWITH_TBB=OFF', '-DWITH_OPENMP=OFF',
        '-DWITH_JPEG=OFF', '-DWITH_PNG=OFF', '-DWITH_TIFF=ON', '-DBUILD_TIFF=ON',
        '-DWITH_WEBP=ON', '-DBUILD_WEBP=ON', '-DWITH_AVIF=OFF', '-DWITH_GDAL=OFF',
        '-DWITH_OPENJPEG=OFF', '-DWITH_JASPER=OFF', '-DBUILD_JASPER=OFF', '-DWITH_OPENEXR=OFF',
        '-DWITH_HARFBUZZ=OFF', '-DWITH_LAPACK=OFF', '-DWITH_FFMPEG=OFF', '-DWITH_MSMF=OFF',
        '-DWITH_DSHOW=OFF', '-DWITH_WIN32UI=OFF', '-DWITH_GTK=OFF', '-DWITH_QT=OFF',
        '-DCPU_BASELINE=SSE3', '-DCPU_DISPATCH='
    )
    & cmake.exe @flags
    if ($LASTEXITCODE -ne 0) { throw "OpenCV 5.1.0 configure failed ($LASTEXITCODE)" }
    # OpenCV embeds the tool paths and compiler command in its build-information resource.
    $info = Join-Path $build 'modules\core\version_string.inc'
    $metadata = [IO.File]::ReadAllText($info).Replace($prefix, '.').Replace($repoRoot.Replace('\','\\'), '.')
    [IO.File]::WriteAllText($info, $metadata, [Text.UTF8Encoding]::new($false))
    & cmake.exe --build $build --parallel ([Math]::Min(8, [Environment]::ProcessorCount))
    if ($LASTEXITCODE -ne 0) { throw "OpenCV 5.1.0 compile failed ($LASTEXITCODE)" }
    & cmake.exe --install $build
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $configuration -PathType Leaf) -or
        -not (Test-Path -LiteralPath $codecLibrary -PathType Leaf)) {
        throw 'OpenCV 5.1.0 installation incomplete'
    }
    Copy-Item -LiteralPath (Join-Path $source '3rdparty\libwebp\COPYING') -Destination (Join-Path $install 'etc\licenses\libwebp-COPYING')
    Set-Content -LiteralPath $ready -Value $buildId -Encoding ascii
}
