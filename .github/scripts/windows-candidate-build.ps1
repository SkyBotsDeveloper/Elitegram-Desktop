$ErrorActionPreference = 'Stop'
$log = Join-Path $env:RUNNER_TEMP 'elitegram-application-build.log'
$buildArgs = @('--build', $env:ELITEGRAM_APP_BUILD, '--config', 'Release', '--target', 'Telegram')
Get-CimInstance Win32_PageFileUsage | Format-Table Name,AllocatedBaseSize,CurrentUsage
Get-CimInstance Win32_PerfFormattedData_PerfOS_Memory |
    Select-Object AvailableMBytes,CommittedBytes,CommitLimit | Format-Table

cmake @buildArgs --parallel 4 -- -k 0 2>&1 | Tee-Object -FilePath $log
if ($LASTEXITCODE -eq 0) { exit 0 }
if (!(Select-String -LiteralPath $log -Pattern 'LINK\s*:\s*fatal error LNK1102\b' -Quiet)) {
    exit $LASTEXITCODE
}

Write-Warning 'Full-symbol link ran out of memory. Retrying the unsigned test candidate link without a PDB.'
$env:_LINK_ = '/DEBUG:NONE'
cmake @buildArgs --parallel 1
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
'ELITEGRAM_CANDIDATE_NO_PDB=1' >> $env:GITHUB_ENV
'The test candidate linked without a PDB after LNK1102. Full-symbol linking remains unverified.' >> $env:GITHUB_STEP_SUMMARY
