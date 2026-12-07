#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Profile,
    [Parameter(Mandatory)] [string] $Backup,
    [Parameter(Mandatory)] [string] $AcceptanceCopy,
    [string] $RecipientCertificate,
    [string] $RecipientKey,
    [switch] $ResumeEncrypted
)

$ErrorActionPreference = 'Stop'

function AbsoluteLocalPath([string] $Path) {
    if (![IO.Path]::IsPathFullyQualified($Path) -or $Path -notmatch '^[A-Za-z]:[\\/]') {
        throw 'Use a fully qualified path on a local drive.'
    }
    $full = [IO.Path]::GetFullPath($Path).TrimEnd([char[]]@('\','/'))
    if ($full.Length -le 2) { throw 'Choose a directory below the drive root.' }
    for ($part = $full; $part -and $part.Length -gt 2; $part = Split-Path -Parent $part) {
        $item = Get-Item -LiteralPath $part -Force -ErrorAction SilentlyContinue
        if ($item -and ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'A profile or destination path contains a link or mount point.'
        }
        if ($part -match '^[A-Za-z]:[\\/]$') { break }
    }
    return $full
}

function IsWithin([string] $Path, [string] $Root) {
    return $Path.Equals($Root, [StringComparison]::OrdinalIgnoreCase) -or
        $Path.StartsWith($Root + '\', [StringComparison]::OrdinalIgnoreCase)
}

function AssertClientStopped {
    if (Get-Process -Name Elitegram -ErrorAction SilentlyContinue) {
        throw 'Close Elitegram Desktop before reading or copying its profile.'
    }
}

function ScanTree([string] $Root, [bool] $Hash) {
    $pending = [Collections.Generic.Stack[string]]::new()
    $pending.Push($Root)
    while ($pending.Count) {
        $folder = $pending.Pop()
        foreach ($item in Get-ChildItem -LiteralPath $folder -Force) {
            if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                throw 'A profile file or directory is a reparse point.'
            }
            $entry = [ordered]@{
                Path = [IO.Path]::GetRelativePath($Root, $item.FullName)
                Directory = $item.PSIsContainer
                Length = if ($item.PSIsContainer) { 0L } else { $item.Length }
            }
            if ($item.PSIsContainer) { $pending.Push($item.FullName) }
            if ($Hash -and !$item.PSIsContainer) {
                $entry.SHA256 = (Get-FileHash -LiteralPath $item.FullName -Algorithm SHA256).Hash
            }
            [pscustomobject]$entry
        }
    }
}

function AssertPrivateRoot([string] $Path) {
    $owner = [Security.Principal.WindowsIdentity]::GetCurrent().User
    $verified = Get-Acl -LiteralPath $Path
    $rules = @($verified.GetAccessRules($true, $true, [Security.Principal.SecurityIdentifier]))
    if (!$verified.AreAccessRulesProtected -or $rules.Count -ne 1 -or
        $rules[0].IdentityReference -ne $owner) {
        throw 'The backup or acceptance directory is not restricted to the current user.'
    }
}

function NewPrivateRoot([string] $Path) {
    $directory = New-Item -ItemType Directory -Path $Path
    $owner = [Security.Principal.WindowsIdentity]::GetCurrent().User
    $acl = [Security.AccessControl.DirectorySecurity]::new()
    $acl.SetAccessRuleProtection($true, $false)
    $acl.SetOwner($owner)
    $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new(
        $owner, 'FullControl', 'ContainerInherit,ObjectInherit', 'None', 'Allow'))
    Set-Acl -LiteralPath $directory.FullName -AclObject $acl
    AssertPrivateRoot $directory.FullName
}

function CopyTree([string] $From, [string] $To, [object[]] $Entries) {
    $null = New-Item -ItemType Directory -Path $To
    foreach ($entry in $Entries | Where-Object Directory | Sort-Object { $_.Path.Length }) {
        $null = New-Item -ItemType Directory -Path (Join-Path $To $entry.Path)
    }
    foreach ($entry in $Entries | Where-Object { !$_.Directory }) {
        [IO.File]::Copy((Join-Path $From $entry.Path), (Join-Path $To $entry.Path), $false)
    }
}

AssertClientStopped
$profileRoot = AbsoluteLocalPath $Profile
$source = AbsoluteLocalPath (Join-Path $profileRoot 'tdata')
$backupRoot = AbsoluteLocalPath $Backup
$acceptanceRoot = AbsoluteLocalPath $AcceptanceCopy
$paths = @($profileRoot, $backupRoot, $acceptanceRoot)
$encrypt = $RecipientCertificate -or $RecipientKey
if ($encrypt -and (!(Test-Path -LiteralPath $RecipientCertificate -PathType Leaf) -or
    !(Test-Path -LiteralPath $RecipientKey -PathType Leaf) -or
    [string]::IsNullOrEmpty($env:ELITEGRAM_PROFILE_BACKUP_PASSWORD))) {
    throw 'An encrypted copy requires the local recipient certificate, key, and session-scoped passphrase.'
}
if ($ResumeEncrypted -and !$encrypt) { throw 'Only an encrypted snapshot can be resumed.' }
for ($i = 0; $i -lt $paths.Count; $i++) {
    for ($j = $i + 1; $j -lt $paths.Count; $j++) {
        if ((IsWithin $paths[$i] $paths[$j]) -or (IsWithin $paths[$j] $paths[$i])) {
            throw 'The source, backup and acceptance directories must be different and non-nested.'
        }
    }
}
if (!(Test-Path -LiteralPath $source -PathType Container)) { throw 'Profile tdata directory is missing.' }
foreach ($destination in @($backupRoot, $acceptanceRoot)) {
    if ($ResumeEncrypted) {
        AssertPrivateRoot $destination
    } elseif ((Test-Path -LiteralPath $destination) -or
        !(Test-Path -LiteralPath (Split-Path -Parent $destination) -PathType Container)) {
        throw 'Both output directories must be new, with an existing parent.'
    }
}

$envelopeTool = Join-Path $PSScriptRoot 'elitegram_profile_envelope.py'
if ($encrypt) {
    $stats = python $envelopeTool stats $source
    if ($LASTEXITCODE) { throw 'Could not inventory the encrypted profile source.' }
    $stats = $stats | ConvertFrom-Json
    $filesCount = $stats.Files
    $bytes = $stats.Bytes
} else {
    $entries = @(ScanTree $source $true | Sort-Object Path)
    $files = @($entries | Where-Object { !$_.Directory })
    $filesCount = $files.Count
    $bytes = ($files | Measure-Object Length -Sum).Sum
}
if (!$filesCount) { throw 'Refusing to declare an empty profile backed up.' }
foreach ($group in @($backupRoot, $acceptanceRoot) | Group-Object { $_.Substring(0, 2).ToUpperInvariant() }) {
    $disk = [IO.DriveInfo]::new($group.Name + '\')
    if ($disk.DriveType -notin 'Fixed','Removable' -or
        $disk.AvailableFreeSpace -le $bytes * $group.Count + 64MB) {
        throw 'A destination is nonlocal or lacks space for the requested copies.'
    }
}

if ($ResumeEncrypted) {
    if (@(Get-ChildItem -LiteralPath $backupRoot -Force).Count -ne 0 -or
        @((Get-ChildItem -LiteralPath $acceptanceRoot -Force) | Where-Object Name -ne 'tdata').Count -ne 0) {
        throw 'The partial snapshot directories contain unexpected entries.'
    }
} else {
    NewPrivateRoot $backupRoot
    NewPrivateRoot $acceptanceRoot
}
$backupData = Join-Path $backupRoot 'tdata'
$acceptanceData = Join-Path $acceptanceRoot 'tdata'
if ($encrypt) {
    $sealed = Join-Path $backupRoot 'encrypted'
    $operation = if ($ResumeEncrypted) { 'resume' } else { 'snapshot' }
    python $envelopeTool $operation $source $acceptanceData $RecipientCertificate $RecipientKey $sealed
    if ($LASTEXITCODE) { throw 'The encrypted profile backup is incomplete. Stop before testing.' }
    AssertClientStopped
    "Encrypted backup checksum manifest SHA-256: $((Get-FileHash -LiteralPath (Join-Path $sealed 'SHA256SUMS.txt') -Algorithm SHA256).Hash)"
    "Verified private backup and separate acceptance copy. Files: $filesCount. Bytes: $bytes."
    return
}
CopyTree $source $backupData $entries
CopyTree $backupData $acceptanceData $entries
AssertClientStopped
$manifest = ConvertTo-Json -InputObject $entries -Depth 3 -Compress
foreach ($check in @($source, $backupData, $acceptanceData)) {
    $verified = @(ScanTree $check $true | Sort-Object Path)
    if ((ConvertTo-Json -InputObject $verified -Depth 3 -Compress) -cne $manifest) {
        throw 'Profile hash or relative path verification failed. Do not use either copy.'
    }
}
AssertClientStopped
Set-Content -LiteralPath (Join-Path $backupRoot 'tdata-sha256.json') -Value $manifest -Encoding utf8NoBOM
"Verified private backup and separate acceptance copy. Files: $filesCount. Bytes: $bytes."
