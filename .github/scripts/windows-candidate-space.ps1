param(
    [Parameter(Mandatory)] [ValidateSet('Restored','BeforeStage','CompletedStage','App')] [string] $Phase,
    [string] $Stage
)

$ErrorActionPreference = 'Stop'
if ($env:RUNNER_ENVIRONMENT -ne 'github-hosted' -or $env:RUNNER_ARCH -ne 'X64') {
    throw 'Disk maintenance requires an ephemeral GitHub x64 runner.'
}
$root = (Resolve-Path -LiteralPath (Join-Path $env:USERPROFILE 'TBuild')).Path
$libs = Join-Path $root 'Libraries\win64'

function Show-Space([string] $Label) {
    $drives = Get-PSDrive -PSProvider FileSystem | Where-Object Name -In 'C','D'
    $free = ($drives | ForEach-Object { '{0}: {1:N2} GiB free' -f $_.Name, ($_.Free / 1GB) }) -join ', '
    Write-Host "$Label | $free | TEMP=$env:TEMP | TMP=$env:TMP"
}

function Remove-CompilerIntermediates([string] $Path, [switch] $IncompleteQt) {
    if (!(Test-Path -LiteralPath $Path -PathType Container)) { return }
    $item = Get-Item -LiteralPath $Path -Force
    $prefix = $libs + [IO.Path]::DirectorySeparatorChar
    if (!$item.FullName.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase) -or
        $item.Attributes.HasFlag([IO.FileAttributes]::ReparsePoint)) {
        throw "Unexpected library cleanup target: $Path"
    }
    if ($IncompleteQt) {
        if ($item.FullName -notin (Join-Path $libs 'qt_6.12.0'), (Join-Path $libs 'Qt-6.12.0')) {
            throw 'Unexpected failed Qt directory.'
        }
        Remove-Item -LiteralPath $item.FullName -Recurse -Force
        Write-Host "Removed the unfinished Qt directory $($item.Name) from the restored cache."
        return
    }
    $removed = 0L
    Get-ChildItem -LiteralPath $item.FullName -Recurse -File -Force |
        Where-Object {
            $_.Extension -in '.obj','.pch','.ipch','.ilk' -and
            $_.FullName -notmatch '[\\/](?:objects-[^\\/]+|\.git|include|patches)(?:[\\/]|$)' -and
            !$_.Attributes.HasFlag([IO.FileAttributes]::ReparsePoint)
        } | ForEach-Object {
            $removed += $_.Length
            Remove-Item -LiteralPath $_.FullName -Force
        }
    if ($removed) { Write-Host ('{0}: reclaimed {1:N2} GiB of compiler intermediates' -f $item.Name, ($removed / 1GB)) }
}

$prunable = @('lzma','xz','zlib','mozjpeg','openssl3','opus','rnnoise','dav1d','openh264',
    'libavif','libwebp','libjxl','libvpx','liblcms2','ffmpeg','libheif','openal-soft',
    'breakpad','tg_angle','qt_6.12.0')
$keys = Join-Path $libs 'cache_keys'
switch ($Phase) {
    'Restored' {
        Show-Space 'After restore, before cleanup'
        $qtKey = Join-Path $keys 'qt_6.12.0'
        if (!(Test-Path -LiteralPath $qtKey -PathType Leaf)) {
            Remove-CompilerIntermediates (Join-Path $libs 'qt_6.12.0') -IncompleteQt
            Remove-CompilerIntermediates (Join-Path $libs 'Qt-6.12.0') -IncompleteQt
        }
        foreach ($name in $prunable) {
            if (Test-Path -LiteralPath (Join-Path $keys $name) -PathType Leaf) {
                Remove-CompilerIntermediates (Join-Path $libs $name)
            }
        }
    }
    'CompletedStage' {
        if ($Stage -in $prunable -and (Test-Path -LiteralPath (Join-Path $keys $Stage) -PathType Leaf)) {
            Remove-CompilerIntermediates (Join-Path $libs $Stage)
        }
    }
    'BeforeStage' {
        if ($env:ELITEGRAM_REQUIRE_PREPARED_CACHE -eq 'true' -and $Stage -ne 'gas-preprocessor') {
            throw "The production build requires completed cache stage $Stage. No dependency rebuild was started."
        }
        $minimum = switch ($Stage) { 'qt_6.12.0' { 18 }; 'tg_owt' { 12 }; 'tde2e' { 10 }; 'tdesktop_rust' { 10 }; default { 3 } }
        Show-Space "Starting dependency $Stage (minimum $minimum GiB)"
        $drive = (Get-Item -LiteralPath $root).PSDrive.Name
        if ((Get-PSDrive $drive).Free -lt $minimum * 1GB) {
            throw "Insufficient $drive drive space for $Stage ($minimum GiB minimum)."
        }
    }
    'App' {
        $drive = [IO.Path]::GetPathRoot($env:ELITEGRAM_APP_BUILD).Substring(0, 1)
        Show-Space 'Before application build (minimum 16 GiB)'
        if ((Get-PSDrive $drive).Free -lt 16GB) { throw "Fewer than 16 GiB remain on ${drive}: for application compilation and linking." }
    }
}
Show-Space $Phase
