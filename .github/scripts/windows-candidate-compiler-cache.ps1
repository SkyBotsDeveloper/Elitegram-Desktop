$ErrorActionPreference = 'Stop'
$tool = New-Item -ItemType Directory (Join-Path $env:RUNNER_TEMP 'sccache-v0.14.0')
$zip = Join-Path $tool 'sccache.zip'
$name = 'sccache-v0.14.0-x86_64-pc-windows-msvc'
Invoke-WebRequest "https://github.com/mozilla/sccache/releases/download/v0.14.0/$name.zip" -OutFile $zip
if ((Get-FileHash -LiteralPath $zip).Hash -ne '74a3ffd4207e8e0e62af7747bd03b42deab0f6dabc7ef0a8cdd950f83f1037c8') {
    throw 'Unexpected sccache binary checksum.'
}
Expand-Archive -LiteralPath $zip -DestinationPath $tool.FullName
Remove-Item -LiteralPath $zip
$exe = Join-Path $tool.FullName "$name/sccache.exe"
& $exe --version
if ($LASTEXITCODE) { throw 'The compiler launcher is unavailable.' }
"ELITEGRAM_SCCACHE=$exe" >> $env:GITHUB_ENV
Get-CimInstance Win32_ComputerSystem | Select-Object NumberOfLogicalProcessors, TotalPhysicalMemory
Get-PSDrive C,D | Select-Object Name, Free

$run = gh api "repos/$env:GITHUB_REPOSITORY/actions/artifacts?name=Elitegram-MSVC-cache-v1&per_page=10" --jq '.artifacts[] | select(.expired==false and .size_in_bytes<=838860800 and .workflow_run.head_branch=="ci/elitegram-v7.4.7") | .workflow_run.id' | Select-Object -First 1
if ($LASTEXITCODE -eq 0 -and $run -match '^\d+$') {
    $prior = gh run view $run -R $env:GITHUB_REPOSITORY --json conclusion,workflowName --jq '.conclusion == "success" and .workflowName == "Elitegram Windows x64 candidate"'
    if ($LASTEXITCODE -eq 0 -and $prior -eq 'true') { "run=$run" >> $env:GITHUB_OUTPUT }
}
