# Builds a minimal Release-only static Qt 6.12.1 SDK for Windows x64 or ARM64 (MSVC, /MT).
# Builds/remediates the prebuilt static Qt SDK consumed by GitHub CI and local static builds.
# CI restores the compressed SDK asset from GitHub Releases (see docs).
# ASCII only: Windows PowerShell 5.1 reads BOM-less scripts as ANSI.
param(
    [ValidateSet('x64', 'arm64')]
    [string]$Arch = 'x64',
    [string]$Prefix = '',
    [string]$HostPrefix = 'C:/Qt/6.12.1-static',
    [string]$WorkDir = '',
    [string]$SourceArchive = ''
)

$ErrorActionPreference = 'Stop'
$QtVersion = '6.12.1'
if (-not $Prefix) {
    if ($Arch -eq 'arm64') { $Prefix = 'C:/Qt/6.12.1-static-arm64' } else { $Prefix = 'C:/Qt/6.12.1-static' }
}
if (-not $WorkDir) {
    if ($Arch -eq 'arm64') { $WorkDir = 'C:/qt-static-build-arm64' } else { $WorkDir = 'C:/qt-static-build' }
}
$Sha256 = 'cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53'
$Urls = @(
    'https://download.qt.io/archive/qt/6.12/6.12.1/submodules/qtbase-everywhere-src-6.12.1.tar.xz',
    'https://mirrors.tuna.tsinghua.edu.cn/qt/archive/qt/6.12/6.12.1/submodules/qtbase-everywhere-src-6.12.1.tar.xz'
)

function Import-VsDevEnvironment {
    param([string]$VsArch)
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) {
        throw 'vswhere.exe not found; install Visual Studio 2022 with the ARM64 MSVC build tools'
    }
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) { throw 'Visual Studio 2022 installation not found' }
    $vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvarsall.bat'
    if (-not (Test-Path $vcvars)) { throw "vcvarsall.bat not found: $vcvars" }
    $envLines = & cmd.exe /c "`"$vcvars`" $VsArch -vcvars_ver=14.44 >nul 2>&1 && set"
    if ($LASTEXITCODE -ne 0) { throw "Failed to initialize the Visual Studio environment ($VsArch)" }
    foreach ($line in $envLines) {
        if ($line -match '^([^=]+)=(.*)$') {
            Set-Item -Path ("Env:" + $Matches[1]) -Value $Matches[2]
        }
    }
}

if ($Arch -eq 'arm64' -and $env:VSCMD_ARG_TGT_ARCH -ne 'arm64') {
    Write-Host 'Importing Visual Studio x64-to-ARM64 cross-build environment (MSVC 14.44)...'
    Import-VsDevEnvironment -VsArch 'amd64_arm64'
}
if ($Arch -eq 'arm64') {
    if ($env:VSCMD_ARG_TGT_ARCH -ne 'arm64') {
        throw 'ARM64 toolchain is not active; run from a Visual Studio amd64_arm64 environment'
    }
    if (-not (Test-Path (Join-Path $HostPrefix 'lib/cmake/Qt6/Qt6Config.cmake'))) {
        throw "ARM64 cross build needs the x64 static host Qt at $HostPrefix (build the x64 SDK first)"
    }
}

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
# Static Qt libraries + static CRT (/MT): -static -static-runtime
$configureArgs = @(
    '-release', '-static', '-static-runtime', '-prefix', $prefixArg,
    '-nomake', 'examples', '-nomake', 'tests', '-no-openssl',
    '-qt-zlib', '-qt-pcre', '-qt-libpng', '-qt-libjpeg', '-qt-freetype', '-qt-harfbuzz'
)
if ($Arch -eq 'arm64') {
    # Cross-compile: ARM64 target libraries + x64 static host tools for moc/rcc/uic.
    $configureArgs += @('-platform', 'win32-arm64-msvc', '-qt-host-path', $HostPrefix.Replace('\', '/'))
}
$configureArgs += @('--', '-DCMAKE_DISABLE_FIND_PACKAGE_zstd=ON')
$logPath = Join-Path $WorkDir 'qt-static-build.log'
Push-Location $buildDir
try {
    Write-Host "Configuring Qt static (Release-only, static CRT, bundled third-party libs)..."
    # Windows PowerShell 5.1 treats redirected native stderr as a terminating
    # error when ErrorActionPreference is Stop; allow it and rely on exit codes.
    $oldEAP = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        & (Join-Path $src 'configure.bat') @configureArgs *> $logPath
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

# PDBs are not needed to build apps and may embed local usernames/build paths
# (e.g. bin/syncqt.pdb); strip them so the published SDK stays desensitized.
Get-ChildItem -Path $Prefix -Recurse -Filter '*.pdb' -File -ErrorAction SilentlyContinue | Remove-Item -Force

Remove-Item -Recurse -Force $WorkDir
$elapsed = [int]((Get-Date) - $started).TotalSeconds
Write-Host "Qt static SDK ready at $Prefix (elapsed ${elapsed}s)"
