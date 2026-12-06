[CmdletBinding()]
param([switch] $Preflight)

$ErrorActionPreference = 'Stop'
$openssl = Get-Command openssl.exe -ErrorAction SilentlyContinue
if ($openssl) {
    $command = $openssl.Source
} else {
    $command = Join-Path $env:ProgramFiles 'Git/usr/bin/openssl.exe'
}
if (!(Test-Path -LiteralPath $command -PathType Leaf)) { throw 'OpenSSL is unavailable.' }
if ($env:ELITEGRAM_DESKTOP_UPDATE_PUBLIC_KEY -cnotmatch '^[a-f0-9]{64}$' -or
    $env:ELITEGRAM_DESKTOP_UPDATE_PUBLIC_KEY -match '^0+$' -or
    $env:ELITEGRAM_ARTIFACT_RECIPIENT_CERT -notmatch '^-----BEGIN CERTIFICATE-----') {
    throw 'Approved updater public pin or artifact recipient is missing.'
}
$cert = Join-Path $env:RUNNER_TEMP 'elitegram-acceptance-recipient.pem'
Set-Content -LiteralPath $cert -Value $env:ELITEGRAM_ARTIFACT_RECIPIENT_CERT -Encoding ascii
& $command x509 -in $cert -noout -checkend 86400
if ($LASTEXITCODE) { throw 'The artifact encryption recipient is invalid or expiring.' }

if ($Preflight) {
    if ($env:TDESKTOP_API_ID -notmatch '^[1-9][0-9]{0,9}$' -or
        $env:TDESKTOP_API_HASH -notmatch '^[a-fA-F0-9]{32}$') {
        throw 'Protected Desktop API credentials are missing or malformed.'
    }
    $probe = Join-Path $env:RUNNER_TEMP 'elitegram-recipient-probe.cms'
    & $command cms -encrypt -binary -aes-256-gcm -in $cert -outform DER -out $probe $cert
    if ($LASTEXITCODE) { throw 'The recipient cannot encrypt the acceptance package.' }
    Remove-Item -LiteralPath $probe
    return
}

$staging = Join-Path $env:RUNNER_TEMP 'elitegram-candidate-artifact'
foreach ($name in 'Elitegram.exe','ElitegramUpdate.exe') {
    $bytes = [IO.File]::ReadAllBytes((Join-Path $staging $name))
    if (![Text.Encoding]::ASCII.GetString($bytes).Contains($env:ELITEGRAM_DESKTOP_UPDATE_PUBLIC_KEY)) {
        throw "Approved public updater pin is missing from $name."
    }
}
$archive = Join-Path $env:RUNNER_TEMP 'elitegram-production-acceptance.zip'
Compress-Archive -Path (Join-Path $staging '*') -DestinationPath $archive
$output = New-Item -ItemType Directory -Path (Join-Path $env:RUNNER_TEMP 'elitegram-production-encrypted')
$envelope = Join-Path $output.FullName 'elitegram-production-acceptance.cms'
& $command cms -encrypt -binary -aes-256-gcm -in $archive -outform DER -out $envelope $cert
if ($LASTEXITCODE -or !(Test-Path -LiteralPath $envelope -PathType Leaf)) {
    throw 'Could not encrypt the production acceptance package.'
}
$hash = (Get-FileHash -LiteralPath $envelope).Hash.ToLowerInvariant()
"$hash  elitegram-production-acceptance.cms" | Set-Content -LiteralPath (Join-Path $output 'SHA256SUMS.txt') -Encoding ascii
Remove-Item -LiteralPath $archive
