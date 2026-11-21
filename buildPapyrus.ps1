#Requires -Version 5.1
<#
.SYNOPSIS
    Compiles the Papyrus scripts in papyrus/Source/Scripts into papyrus/Scripts with the Creation Kit's compiler.

.DESCRIPTION
    The compiled .pex files are committed, so buildRelease.ps1 (and the CI build) stage them without a game install. Run
    this after changing a .psc and commit both.

    The compiler needs the vanilla script sources: an extracted Data\Source\Scripts or Data\Scripts\Source folder that
    holds TESV_Papyrus_Flags.flg, or else Data\Scripts.zip, which the Creation Kit installs and which is extracted to a
    temporary folder for the compile. The compiler writes the source's full path, the user name and the machine name
    into each .pex; they are replaced with the file name and empty strings, which the game does not read.

.PARAMETER SkyrimPath
    The Skyrim Special Edition folder that holds "Papyrus Compiler\PapyrusCompiler.exe". Defaults to $env:SKYRIM_PATH,
    then the installed path in the registry, then the Steam libraries.
#>
[CmdletBinding()]
param(
    [string]$SkyrimPath = $env:SKYRIM_PATH
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

$RepoRoot = $PSScriptRoot
$SourceDir = Join-Path $RepoRoot "papyrus\Source\Scripts"
$OutputDir = Join-Path $RepoRoot "papyrus\Scripts"
$FlagsFile = "TESV_Papyrus_Flags.flg"

function Write-Step($msg) { Write-Host "==> $msg" -ForegroundColor Cyan }

function Find-SkyrimFolder {
    if ($SkyrimPath) {
        if (-not (Test-Path (Join-Path $SkyrimPath "Papyrus Compiler\PapyrusCompiler.exe"))) {
            throw "No Papyrus Compiler\PapyrusCompiler.exe under $SkyrimPath. Install the Creation Kit there."
        }
        return $SkyrimPath
    }

    $candidates = @()
    $installed = Get-ItemProperty "HKLM:\SOFTWARE\WOW6432Node\Bethesda Softworks\Skyrim Special Edition" -ErrorAction SilentlyContinue
    if ($installed -and $installed.PSObject.Properties["installed path"]) { $candidates += $installed."installed path" }
    $steam = Get-ItemProperty "HKCU:\Software\Valve\Steam" -ErrorAction SilentlyContinue
    if ($steam -and $steam.PSObject.Properties["SteamPath"]) {
        $libraries = @($steam.SteamPath)
        $folders = Join-Path $steam.SteamPath "steamapps\libraryfolders.vdf"
        if (Test-Path $folders) {
            $libraries += @(Select-String -Path $folders -Pattern '"path"\s+"([^"]+)"' |
                    ForEach-Object { $_.Matches[0].Groups[1].Value -replace '\\\\', '\' })
        }
        $candidates += @($libraries | ForEach-Object { Join-Path $_ "steamapps\common\Skyrim Special Edition" })
    }
    foreach ($folder in $candidates) {
        if (Test-Path (Join-Path $folder "Papyrus Compiler\PapyrusCompiler.exe")) { return $folder }
    }
    throw "No Skyrim Special Edition folder with the Creation Kit's Papyrus compiler was found. Pass -SkyrimPath or set SKYRIM_PATH."
}

function Expand-VanillaSources([string]$Zip, [string]$Destination) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [IO.Compression.ZipFile]::OpenRead($Zip)
    try {
        New-Item -ItemType Directory -Path $Destination -Force | Out-Null
        foreach ($entry in $archive.Entries) {
            if ($entry.FullName -match '^Source/Scripts/[^/]+\.(psc|flg)$') {
                [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $Destination $entry.Name), $true)
            }
        }
    }
    finally { $archive.Dispose() }
}

function Read-PexString([byte[]]$Bytes, [int]$Offset) {
    # A big-endian length, then that many bytes.
    $length = ($Bytes[$Offset] -shl 8) -bor $Bytes[$Offset + 1]
    return [pscustomobject]@{ Text = [Text.Encoding]::ASCII.GetString($Bytes, $Offset + 2, $length); End = $Offset + 2 + $length }
}

function ConvertTo-PexString([string]$Text) {
    $body = [Text.Encoding]::ASCII.GetBytes($Text)
    # The comma keeps PowerShell from unrolling the array.
    return , [byte[]](@([byte]($body.Length -shr 8), [byte]($body.Length -band 0xFF)) + $body)
}

function Write-SanitizedPex([string]$Path, [string]$Destination) {
    # Skyrim's header, big-endian: the magic 0xFA57C0DE, the version, the game ID and the compile time (16 bytes in
    # all), then the source path, the user name and the machine name. Nothing after them points back into the header.
    $bytes = [IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -lt 18 -or $bytes[0] -ne 0xFA -or $bytes[1] -ne 0x57 -or $bytes[2] -ne 0xC0 -or $bytes[3] -ne 0xDE) {
        throw "$Path is not a Skyrim .pex"
    }
    $source = Read-PexString $bytes 16
    $user = Read-PexString $bytes $source.End
    $machine = Read-PexString $bytes $user.End
    $header = [byte[]]($bytes[0..15])
    $rest = [byte[]]($bytes[$machine.End..($bytes.Length - 1)])
    $strings = (ConvertTo-PexString (Split-Path $source.Text -Leaf)) + (ConvertTo-PexString "") + (ConvertTo-PexString "")
    [IO.File]::WriteAllBytes($Destination, [byte[]]($header + $strings + $rest))
}

$skyrim = Find-SkyrimFolder
$compiler = Join-Path $skyrim "Papyrus Compiler\PapyrusCompiler.exe"
Write-Step "Using $compiler"

$temp = Join-Path ([IO.Path]::GetTempPath()) ("MRFPapyrus-" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $temp | Out-Null
try {
    $vanilla = @("Data\Source\Scripts", "Data\Scripts\Source") | ForEach-Object { Join-Path $skyrim $_ } |
        Where-Object { Test-Path (Join-Path $_ $FlagsFile) } | Select-Object -First 1
    if (-not $vanilla) {
        $zip = Join-Path $skyrim "Data\Scripts.zip"
        if (-not (Test-Path $zip)) { throw "No vanilla script sources: neither an extracted folder with $FlagsFile nor $zip." }
        Write-Step "Extracting the vanilla sources from $zip"
        $vanilla = Join-Path $temp "vanilla"
        Expand-VanillaSources $zip $vanilla
    }
    Write-Step "Vanilla sources: $vanilla"

    $compiled = Join-Path $temp "out"
    New-Item -ItemType Directory -Path $compiled, $OutputDir -Force | Out-Null
    foreach ($script in Get-ChildItem $SourceDir -Filter "*.psc") {
        Write-Step "Compiling $($script.Name)"
        & $compiler $script.FullName "-f=$FlagsFile" "-i=$SourceDir;$vanilla" "-o=$compiled" "-op"
        $pex = Join-Path $compiled ($script.BaseName + ".pex")
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path $pex)) { throw "Compiling $($script.Name) failed." }
        Write-SanitizedPex $pex (Join-Path $OutputDir ($script.BaseName + ".pex"))
    }
}
finally {
    Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Step "Done. Compiled scripts are in $OutputDir"
