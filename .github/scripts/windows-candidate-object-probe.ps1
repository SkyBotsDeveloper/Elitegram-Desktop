$ErrorActionPreference = 'Stop'
$build = (Resolve-Path -LiteralPath $env:ELITEGRAM_APP_BUILD).Path
$ninjaArgs = @('-C', $build, '-f', 'build-Release.ninja')
$objects = @(ninja @ninjaArgs -t targets all | ForEach-Object {
    if ($_ -match '^(.+\.obj): CXX_COMPILER__') { $Matches[1] }
})
if ($LASTEXITCODE -ne 0 -or !$objects.Count) { throw 'Could not enumerate Release C++ objects.' }

$longest = ($objects | ForEach-Object { (Join-Path $build $_).Length } | Measure-Object -Maximum).Maximum
Write-Host "Longest Release C++ object path: $longest characters"
if ($longest -ge 260) { throw 'A Release C++ object path still exceeds the MSVC path limit.' }

foreach ($name in 'scanlineconverter.cpp.obj', 'dialogs_widget.cpp.obj', 'history_view_list_widget.cpp.obj') {
    $probe = @($objects.Where({ (Split-Path -Leaf $_) -eq $name }))
    if ($probe.Count -ne 1) { throw "Could not identify the Release $name target." }

    $path = Join-Path $build $probe[0]
    Write-Host "Compiling previous failure first ($($path.Length) characters): $path"
    ninja @ninjaArgs -j 4 $probe[0]
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "The $name compiler probe failed."
    }
}
