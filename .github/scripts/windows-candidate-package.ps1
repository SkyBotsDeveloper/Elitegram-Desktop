$ErrorActionPreference = 'Stop'
$build = (Resolve-Path -LiteralPath (Join-Path $env:ELITEGRAM_APP_BUILD 'Release')).Path
$staging = New-Item -ItemType Directory (Join-Path $env:RUNNER_TEMP 'elitegram-candidate-artifact')
foreach ($name in 'Elitegram.exe', 'ElitegramUpdate.exe', 'modules/x64/d3d/d3dcompiler_47.dll') {
    if (!(Test-Path -LiteralPath (Join-Path $build $name) -PathType Leaf)) {
        throw "Missing runtime file: $name"
    }
}
$version = (Get-Item -LiteralPath (Join-Path $build 'Elitegram.exe')).VersionInfo
if ($version.ProductName -ne 'Elitegram Desktop' -or
    $version.FileVersion -notmatch '^7\.5\.1(?:\.0)?$' -or
    $version.ProductVersion -notmatch '^1\.1\.0(?:\.0)?$') {
    throw 'Unexpected application brand or version.'
}
python Telegram/build/elitegram_update_release.py check-image (Join-Path $build 'Elitegram.exe')
if ($LASTEXITCODE) { throw 'Elitegram.exe is outside the updater image format or size limit.' }
Copy-Item -LiteralPath @((Join-Path $build 'Elitegram.exe'), (Join-Path $build 'ElitegramUpdate.exe')) -Destination $staging
Get-ChildItem -LiteralPath $build -Filter '*.dll' -File | Copy-Item -Destination $staging
Copy-Item -LiteralPath (Join-Path $build 'modules') -Destination $staging -Recurse
Copy-Item -LiteralPath 'LICENSE','LEGAL' -Destination $staging
@(
    "Source: $env:GITHUB_SHA"
    'Elitegram Desktop 1.1.0 candidate, based on Telegram Desktop 7.5.1.'
    if ($env:ELITEGRAM_PRODUCTION_ACCEPTANCE -eq 'true') {
        'Windows x64, optimized Release configuration. Production API acceptance candidate, unsigned Authenticode.'
        'Isolated owner acceptance only. Preserve the installed client and original profile.'
    } else {
        'Windows x64, optimized Release configuration. Unsigned synthetic test candidate.'
        'Built with the upstream test API. Use only disposable profiles without authenticated sessions.'
    }
    if ($env:ELITEGRAM_CANDIDATE_NO_PDB -eq '1') {
        'The test executable was linked without a PDB after MSVC LNK1102.'
    }
) | Set-Content -LiteralPath (Join-Path $staging 'BUILD.txt') -Encoding utf8
Get-ChildItem -LiteralPath $staging -Recurse -File | Sort-Object FullName | ForEach-Object {
    $relative = [IO.Path]::GetRelativePath($staging.FullName, $_.FullName).Replace('\','/')
    '{0}  {1}' -f (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant(), $relative
} | Set-Content -LiteralPath (Join-Path $staging 'SHA256SUMS.txt') -Encoding ascii
Get-Content -LiteralPath (Join-Path $staging 'SHA256SUMS.txt') >> $env:GITHUB_STEP_SUMMARY
