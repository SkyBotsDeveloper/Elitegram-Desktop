$ErrorActionPreference = 'Stop'
if ($env:RUNNER_ENVIRONMENT -ne 'github-hosted' -or $env:RUNNER_ARCH -ne 'X64') {
    throw 'This build preparation is restricted to an ephemeral GitHub x64 runner.'
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$instances = & $vswhere -products '*' -format json | ConvertFrom-Json
$toolset = foreach ($instance in $instances) {
    $root = $instance.installationPath
    $vcvars = Join-Path $root 'VC\Auxiliary\Build\vcvars64.bat'
    $tool = Get-ChildItem (Join-Path $root 'VC\Tools\MSVC') -Directory -Filter '14.44.*' -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending | Select-Object -First 1
    if ((Test-Path -LiteralPath $vcvars) -and $tool) {
        @{ Vcvars = $vcvars; Version = $tool.Name }
        break
    }
}
if (!$toolset) { throw 'The runner does not have the required MSVC 14.44 toolset.' }
if (!(Test-Path -LiteralPath (Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\Include\10.0.26100.0\um\Windows.h'))) {
    throw 'Windows SDK 10.0.26100.0 is unavailable.'
}

$drive = (Get-Item -LiteralPath (Join-Path $env:USERPROFILE 'TBuild')).PSDrive.Name
$before = (Get-PSDrive $drive).Free / 1GB
if ($drive -eq 'C' -and $before -lt 45) {
    $discard = @('C:\Android\android-sdk', 'C:\Miniconda', 'C:\ghcup', 'C:\cabal',
        'C:\vcpkg', 'C:\tools\kotlinc', 'C:\tools\selenium',
        'C:\Program Files\PostgreSQL', 'C:\Program Files\MongoDB',
        'C:\Program Files\LLVM', 'C:\ProgramData\DockerDesktop')
    foreach ($path in $discard) {
        $item = Get-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
        if ($item -and $item.FullName -eq $path -and !$item.Attributes.HasFlag([IO.FileAttributes]::ReparsePoint)) {
            Remove-Item -LiteralPath $path -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
}
$after = (Get-PSDrive $drive).Free / 1GB
Write-Host ('{0}: {1:N1} GiB -> {2:N1} GiB free; MSVC {3}; SDK 10.0.26100.0' -f $drive, $before, $after, $toolset.Version)
if ($after -lt 28) { throw 'Fewer than 28 GiB available for the upstream dependency build.' }

$pythonVersion = ((python --version) -split ' ')[1]
if ($LASTEXITCODE -or $pythonVersion -notmatch '^3\.10\.') { throw 'Python 3.10 is required.' }
$fingerprints = @(
    'Telegram/build/prepare/prepare.py',
    'Telegram/build/prepare/msvc.py',
    'Telegram/build/qt_version.py'
) | ForEach-Object { (Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash }
$cacheInput = $fingerprints + @($toolset.Version, $pythonVersion, $env:ImageOS, '10.0.26100.0', 'Qt-6.12.0', 'both-configs')
$cacheHash = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($cacheInput -join ':')))
"ELITEGRAM_VCVARS=$($toolset.Vcvars)" >> $env:GITHUB_ENV
"key=elitegram-windows-x64-$cacheHash" >> $env:GITHUB_OUTPUT
