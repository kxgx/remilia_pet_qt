# Builds a minimal Release-only static Qt 6.12.1 SDK for Windows x64 (MSVC, /MT).
# Builds/remediates the prebuilt static Qt SDK consumed by GitHub CI and local static builds.
# CI restores the compressed SDK asset from GitHub Releases (see docs).
# ASCII only: Windows PowerShell 5.1 reads BOM-less scripts as ANSI.
param(
    [string]$Prefix = 'C:/Qt/6.12.1-static',
    [string]$WorkDir = 'C:/qt-static-build',
    [string]$SourceArchive = ''
)

$ErrorActionPreference = 'Stop'
$QtVersion = '6.12.1'
$Sha256 = 'cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53'
$Urls = @(
    'https://download.qt.io/archive/qt/6.12/6.12.1/submodules/qtbase-everywhere-src-6.12.1.tar.xz',
    'https://mirrors.tuna.tsinghua.edu.cn/qt/archive/qt/6.12/6.12.1/submodules/qtbase-everywhere-src-6.12.1.tar.xz'
)

if (Test-Path (Join-Path $Prefix 'lib/cmake/Qt6/Qt6Config.cmake')) {
    Write-Host "Qt static SDK already present at $Prefix"
    exit 0
}

foreach ($dir in @('C:\Program Files\CMake\bin', 'C:\Program Files\ninja-win', 'C:\Program Files\Ninja')) {
    if (Test-Path $dir) { $env:PATH = "$dir;$env:PATH" }
}
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) { throw 'cmake not found in PATH' }
if (-not (Get-Command ninja -ErrorAction SilentlyContinue)) { throw 'ninja not found in PATH' }
if (-not (Get-Command tar.exe -ErrorAction SilentlyContinue)) { throw 'tar.exe not found' }

$started = Get-Date
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
$archive = Join-Path $WorkDir 'qtbase-everywhere-src-6.12.1.tar.xz'

if ($SourceArchive) {
    if (-not (Test-Path $SourceArchive)) { throw "SourceArchive not found: $SourceArchive" }
    Copy-Item -LiteralPath $SourceArchive -Destination $archive -Force
}
else {
    $downloaded = $false
    foreach ($url in $Urls) {
        Write-Host "Downloading $url"
        & curl.exe -L --fail --retry 5 --retry-all-errors --retry-delay 5 -o $archive $url
        if ($LASTEXITCODE -eq 0 -and (Test-Path $archive) -and ((Get-Item $archive).Length -gt 40000000)) {
            $downloaded = $true
            break
        }
        Write-Warning "Download failed from $url"
    }
    if (-not $downloaded) { throw 'Qt source download failed (all mirrors)' }
}

$sha = [System.Security.Cryptography.SHA256]::Create()
$stream = [System.IO.File]::OpenRead($archive)
try {
    $hashBytes = $sha.ComputeHash($stream)
}
finally {
    $stream.Dispose()
    $sha.Dispose()
}
$hash = ([System.BitConverter]::ToString($hashBytes)).Replace('-', '').ToLowerInvariant()
if ($hash -ne $Sha256) {
    throw "Qt source SHA256 mismatch: got $hash"
}

Write-Host "Extracting Qt $QtVersion source..."
& tar.exe -xf $archive -C $WorkDir
if ($LASTEXITCODE -ne 0) { throw "tar extraction failed ($LASTEXITCODE)" }
$src = Join-Path $WorkDir "qtbase-everywhere-src-$QtVersion"
if (-not (Test-Path (Join-Path $src 'configure.bat'))) { throw "Qt source not found at $src" }
$buildDir = Join-Path $WorkDir 'build'
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null

$prefixArg = $Prefix.Replace('\', '/')
$logPath = Join-Path $WorkDir 'qt-static-build.log'
Push-Location $buildDir
try {
    Write-Host "Configuring Qt static (Release-only, static CRT, bundled third-party libs)..."
    # Windows PowerShell 5.1 treats redirected native stderr as a terminating
    # error when ErrorActionPreference is Stop; allow it and rely on exit codes.
    $oldEAP = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        & (Join-Path $src 'configure.bat') -release -static -static-runtime -prefix $prefixArg `
            -nomake examples -nomake tests -no-openssl `
            -qt-zlib -qt-pcre -qt-libpng -qt-libjpeg -qt-freetype -qt-harfbuzz `
            -- -DCMAKE_DISABLE_FIND_PACKAGE_zstd=ON *> $logPath
        $configureExit = $LASTEXITCODE
    }
    finally {
        $ErrorActionPreference = $oldEAP
    }
    if ($configureExit -ne 0) {
        Write-Host '--- Qt configure log tail ---'
        Get-Content $logPath -Tail 80
        throw "Qt configure failed ($configureExit)"
    }
    Write-Host 'Qt configure finished.'

    Write-Host 'Building Qt static (this takes a while on a cache miss)...'
    $ErrorActionPreference = 'Continue'
    try {
        & cmake --build . --parallel *>> $logPath
        $buildExit = $LASTEXITCODE
    }
    finally {
        $ErrorActionPreference = $oldEAP
    }
    if ($buildExit -ne 0) {
        Write-Host '--- Qt build log tail ---'
        Get-Content $logPath -Tail 120
        throw "Qt build failed ($buildExit)"
    }
    Write-Host 'Qt build finished.'

    Write-Host "Installing Qt static SDK to $Prefix"
    $ErrorActionPreference = 'Continue'
    try {
        & cmake --install . *>> $logPath
        $installExit = $LASTEXITCODE
    }
    finally {
        $ErrorActionPreference = $oldEAP
    }
    if ($installExit -ne 0) {
        Write-Host '--- Qt install log tail ---'
        Get-Content $logPath -Tail 80
        throw "Qt install failed ($installExit)"
    }
    Write-Host 'Qt install finished.'
}
finally {
    Pop-Location
}

if (-not (Test-Path (Join-Path $Prefix 'lib/cmake/Qt6/Qt6Config.cmake'))) {
    throw "Qt static SDK install incomplete: missing Qt6Config.cmake under $Prefix"
}

Remove-Item -Recurse -Force $WorkDir
$elapsed = [int]((Get-Date) - $started).TotalSeconds
Write-Host "Qt static SDK ready at $Prefix (elapsed ${elapsed}s)"
