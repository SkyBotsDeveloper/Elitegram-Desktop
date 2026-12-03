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
        @{ Vcvars = $vcvars; Version = $tool.Name; VS = $root; VC = $tool.FullName }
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

$atlComponent = 'Microsoft.VisualStudio.Component.VC.14.44.17.14.ATL'
$atlFiles = @('atlmfc/include/atlbase.h', 'atlmfc/include/atlcomcli.h', 'atlmfc/lib/x64/atls.lib')
$missingAtl = @($atlFiles | Where-Object { !(Test-Path -LiteralPath (Join-Path $toolset.VC $_) -PathType Leaf) })
if ($missingAtl.Count) {
    Write-Host "Selected MSVC $($toolset.Version) is missing: $($missingAtl -join ', ')"
    $setup = Join-Path (Split-Path -Parent $vswhere) 'setup.exe'
    $arguments = @('modify', '--installPath', ('"{0}"' -f $toolset.VS),
        '--add', $atlComponent, '--quiet', '--norestart', '--nocache')
    $installer = Start-Process -FilePath $setup -ArgumentList $arguments -WindowStyle Hidden -Wait -PassThru
    if ($installer.ExitCode -notin 0, 3010) {
        throw "Visual Studio ATL installation failed (exit $($installer.ExitCode))."
    }
}
$atlInstances = @(& $vswhere -products '*' -requires $atlComponent -property installationPath)
if ($toolset.VS -notin $atlInstances) { throw 'The matching ATL component is absent from the selected Visual Studio instance.' }
foreach ($file in $atlFiles) {
    if (!(Test-Path -LiteralPath (Join-Path $toolset.VC $file) -PathType Leaf)) {
        throw "Missing MSVC $($toolset.Version) file: $file"
    }
}
foreach ($file in 'DIA SDK/include/dia2.h', 'DIA SDK/lib/amd64/diaguids.lib') {
    if (!(Test-Path -LiteralPath (Join-Path $toolset.VS $file) -PathType Leaf)) {
        throw "Missing Breakpad prerequisite: $file"
    }
}
if ((Get-PSDrive $drive).Free / 1GB -lt 28) { throw 'Fewer than 28 GiB free after installing ATL.' }

$probe = New-Item -ItemType Directory (Join-Path $env:RUNNER_TEMP 'elitegram-toolchain-probe')
@'
#include <atlbase.h>
#include <atlcomcli.h>
int main() {
    ATL::CComPtr<IUnknown> value;
    return value ? 1 : 0;
}
'@ | Set-Content -LiteralPath (Join-Path $probe.FullName 'atl.cpp') -Encoding ascii
@"
@echo off
call "$($toolset.Vcvars)" 10.0.26100.0 -vcvars_ver=14.44 || exit /b 1
for %%P in (cl link nmake msbuild cmake ninja git nuget python) do (
  where %%P >nul || (echo Required build tool not found: %%P & exit /b 1)
)
cd /d "$($probe.FullName)"
cl /nologo /EHsc /MT atl.cpp atls.lib ole32.lib /Fe:atl-probe.exe || exit /b 1
atl-probe.exe
"@ | Set-Content -LiteralPath (Join-Path $probe.FullName 'probe.cmd') -Encoding ascii
& cmd.exe /d /c (Join-Path $probe.FullName 'probe.cmd')
if ($LASTEXITCODE -ne 0) { throw 'The native x64 ATL compile and link probe failed.' }
Write-Host "ATL headers, x64 atls.lib, DIA SDK and build tools verified for MSVC $($toolset.Version)."

$pythonVersion = ((python --version) -split ' ')[1]
if ($LASTEXITCODE -or $pythonVersion -notmatch '^3\.10\.') { throw 'Python 3.10 is required.' }
$fingerprints = @(
    'Telegram/build/prepare/prepare.py',
    'Telegram/build/prepare/msvc.py',
    'Telegram/build/qt_version.py'
) | ForEach-Object { (Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash }
$cacheInput = $fingerprints + @($toolset.Version, $pythonVersion, $env:ImageOS, $atlComponent, '10.0.26100.0', 'Qt-6.12.0', 'both-configs')
$cacheHash = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($cacheInput -join ':')))
$profileHash = (Get-FileHash -LiteralPath '.github/scripts/windows-candidate-prepare.py' -Algorithm SHA256).Hash.Substring(0, 16)
"ELITEGRAM_VCVARS=$($toolset.Vcvars)" >> $env:GITHUB_ENV
"key=elitegram-windows-x64-$cacheHash-qt-release-$profileHash" >> $env:GITHUB_OUTPUT
"legacy-key=elitegram-windows-x64-$cacheHash" >> $env:GITHUB_OUTPUT
