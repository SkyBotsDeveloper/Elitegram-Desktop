$ErrorActionPreference = 'Stop'
if ($env:RUNNER_ENVIRONMENT -ne 'github-hosted') { throw 'Use a disposable GitHub runner.' }
$artifact = Join-Path $env:RUNNER_TEMP 'elitegram-candidate-artifact'
foreach ($row in Get-Content -LiteralPath (Join-Path $artifact 'SHA256SUMS.txt')) {
    if ($row -notmatch '^([a-f0-9]{64})  ([\w./-]+)$') { throw 'Invalid manifest row.' }
    $expected = $Matches[1]
    $file = [IO.Path]::GetFullPath((Join-Path $artifact $Matches[2]))
    if (!$file.StartsWith($artifact + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase) -or
        (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $expected) {
        throw 'Artifact checksum verification failed.'
    }
}

$test = New-Item -ItemType Directory (Join-Path $env:RUNNER_TEMP 'elitegram-synthetic-upgrade')
$env:APPDATA = (New-Item -ItemType Directory (Join-Path $test 'appdata')).FullName
$env:LOCALAPPDATA = (New-Item -ItemType Directory (Join-Path $test 'localappdata')).FullName
$candidate = Join-Path $artifact 'Elitegram.exe'
if (Test-Path -LiteralPath (Join-Path $artifact 'Updater.exe')) {
    throw 'The legacy Telegram updater must not ship in this candidate.'
}
$helper = Join-Path $artifact 'ElitegramUpdate.exe'
$disabled = Start-Process -FilePath $helper -ArgumentList 'apply','1','.', '.' -WorkingDirectory $test.FullName -WindowStyle Hidden -PassThru
try {
    if (!$disabled.WaitForExit(10000)) {
        $disabled.Kill()
        $disabled.WaitForExit()
        throw 'The Elitegram updater did not refuse the invalid request.'
    }
    if ($disabled.ExitCode -ne 1) { throw 'The Elitegram helper must refuse an invalid installation request.' }
} finally {
    $disabled.Dispose()
}
$unsigned = Join-Path $test 'unsigned-update-fixture'
Set-Content -LiteralPath $unsigned -Value 'This is not an authenticated Elitegram update.'
$process = Start-Process -FilePath $candidate -ArgumentList ('-installupdate "' + $unsigned + '"') -WorkingDirectory $test.FullName -WindowStyle Hidden -PassThru
try {
    if (!$process.WaitForExit(10000)) {
        $process.Kill()
        $process.WaitForExit()
        throw 'The legacy update entry point did not refuse the request.'
    }
    if ($process.ExitCode -ne 1) { throw 'Unexpected legacy update exit code.' }
} finally {
    $process.Dispose()
}
$profile = (New-Item -ItemType Directory (Join-Path $test 'profile')).FullName
$zip = Join-Path $test 'baseline.zip'
$url = 'https://github.com/SkyBotsDeveloper/Elitegram-Desktop/releases/download/v1.0.0/Elitegram-Desktop-v1.0.0-Windows-x64.zip'
Invoke-WebRequest -Uri $url -OutFile $zip
if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne 'ea691523d539d3a2106c09e4061d876a8945f72741d93b2fe95de09056cee22c') {
    throw 'The published baseline ZIP does not match the pinned SHA-256.'
}
Expand-Archive -LiteralPath $zip -DestinationPath (Join-Path $test 'baseline')
$baseline = @(Get-ChildItem -LiteralPath (Join-Path $test 'baseline') -Filter 'Elitegram.exe' -File -Recurse)
if ($baseline.Count -ne 1) { throw 'Baseline ZIP does not contain exactly one Elitegram.exe.' }

function Invoke-Startup([string] $exe, [bool] $requireRead) {
    $arg = '-workdir "' + $profile + '"'
    $process = Start-Process -FilePath $exe -ArgumentList $arg -WorkingDirectory (Split-Path -Parent $exe) -WindowStyle Hidden -PassThru
    try {
        $keyFile = Join-Path $profile 'tdata/key_datas'
        for ($attempt = 0; $attempt -lt 40; $attempt++) {
            if ($process.HasExited) { throw "Client exited early with code $($process.ExitCode)." }
            if (Test-Path -LiteralPath $keyFile) { break }
            Start-Sleep -Seconds 1
        }
        Start-Sleep -Seconds 10
        if ($process.HasExited) { throw "Client failed during startup with code $($process.ExitCode)." }
        $key = Get-Item -LiteralPath $keyFile
        if (!$key.Length) { throw 'No local key data was written.' }
        if ($requireRead) {
            $log = Get-Content -Raw -LiteralPath (Join-Path $profile 'log.txt')
            if ($log -notmatch 'App Info: reading encrypted info' -or $log -match 'App Error: (bad accounts count|no accounts read|could not decrypt info)') {
                throw 'Candidate did not demonstrate successful legacy account-list decoding.'
            }
        }
    } finally {
        if (!$process.HasExited) {
            if (!$process.CloseMainWindow() -or !$process.WaitForExit(5000)) {
                $process.Kill()
                $process.WaitForExit()
            }
        }
        $process.Dispose()
    }
}

Invoke-Startup $baseline[0].FullName $false
$keyPath = Join-Path $profile 'tdata/key_datas'
$legacyHash = (Get-FileHash -LiteralPath $keyPath -Algorithm SHA256).Hash
Invoke-Startup $candidate $true
if ((Get-FileHash -LiteralPath $keyPath -Algorithm SHA256).Hash -eq $legacyHash) {
    throw 'The fixture did not exercise a key file rewrite.'
}
Invoke-Startup $candidate $true
'Checksums, updater refusals, startup, synthetic legacy key migration and candidate restart passed. Authenticated retention and account features require local acceptance.' >> $env:GITHUB_STEP_SUMMARY
