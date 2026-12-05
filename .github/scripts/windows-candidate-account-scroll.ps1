$ErrorActionPreference = 'Stop'
$exe = Join-Path $env:ELITEGRAM_APP_BUILD 'Release/test_main_menu_accounts.exe'
$screenshots = New-Item -ItemType Directory (Join-Path $env:RUNNER_TEMP 'elitegram-account-scroll')
$env:ELITEGRAM_ACCOUNT_SCROLL_SCREENSHOTS = $screenshots.FullName
$env:QT_FORCE_STDERR_LOGGING = '1'
$widths = @()
$failures = @()
foreach ($scale in '1','1.5') {
    $env:QT_SCALE_FACTOR = $scale
    $stdout = Join-Path $screenshots.FullName "$scale.out.txt"
    $stderr = Join-Path $screenshots.FullName "$scale.err.txt"
    $result = Start-Process -FilePath $exe -WorkingDirectory $screenshots.FullName -WindowStyle Hidden -RedirectStandardOutput $stdout -RedirectStandardError $stderr -PassThru
    if (!$result.WaitForExit(90000)) {
        $result.Kill()
        throw "Account scroll fixture timed out at ${scale}x."
    }
    Get-Content -LiteralPath $stdout, $stderr
    if ($result.ExitCode -ne 0) {
        $failures += "Account scroll fixture failed at ${scale}x ($($result.ExitCode))."
        Get-WinEvent -FilterHashtable @{
            LogName = 'Application'
            ProviderName = 'Application Error'
            StartTime = $result.StartTime.AddMinutes(-1)
        } -ErrorAction SilentlyContinue | Where-Object Message -Match 'test_main_menu_accounts.exe' |
            Select-Object -First 1 -ExpandProperty Message
        continue
    }
    foreach ($count in 25,100) {
        if (!(Test-Path -LiteralPath (Join-Path $screenshots.FullName "accounts-$count-${scale}x.png"))) {
            throw "Missing $count-row screenshot at ${scale}x."
        }
    }
    $png = [IO.File]::ReadAllBytes((Join-Path $screenshots.FullName "accounts-25-${scale}x.png"))
    $widths += ([int]$png[16] -shl 24) -bor ([int]$png[17] -shl 16) -bor ([int]$png[18] -shl 8) -bor $png[19]
}
if ($failures.Count) { throw ($failures -join ' ') }
if ($widths[0] -ge $widths[1]) { throw 'Higher Qt scaling did not produce a wider rendered sidebar.' }
