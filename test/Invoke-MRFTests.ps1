<#
.SYNOPSIS
    Runs the MeshReloadFramework in-game cases (test/README.md) and writes a results table.
.DESCRIPTION
    The cases are in the MRFTest plugin (test/plugin/cases, in the order test/plugin/Cases.cpp lists them); this script
    sets the game up, starts the run with the plugin's "runcases" command and writes down what it reports.
    Without -Attach: backs up the MO2 profile, deploys the built framework and the MRFTest plugin, starts the game
    through MO2, loads the configured save, runs the cases, quits the game and restores the profile.
    With -Attach: runs against a game that already has both plugins loaded and a save loaded, and leaves it running.
.EXAMPLE
    ./test/Invoke-MRFTests.ps1
.EXAMPLE
    ./test/Invoke-MRFTests.ps1 -Attach -Name skeleton*, facegen
.EXAMPLE
    ./test/Invoke-MRFTests.ps1 -Keep -Name audit-start   # set up, start the game and leave it running

.EXAMPLE
    ./test/Invoke-MRFTests.ps1 -Coverage                 # check every README row and API entry has a case; no game
#>
param(
    # Cases to run, by name (* and ? allowed); all when empty.
    [string[]]$Name = @(),
    # Scenes to run; all when empty.
    [string[]]$Scene = @(),
    # Use the running game instead of setting one up.
    [switch]$Attach,
    # Leave the game running and the instance set up afterwards (restore later with Restore-MRFTest -Backup <path>).
    [switch]$Keep,
    # Settings that override MRFTest.config.psd1, e.g. @{ Save = "MySave" }.
    [hashtable]$Config = @{},
    # Only check the cases against the README's reload matrix and API tables (Get-MRFCoverage); needs no game.
    [switch]$Coverage,
    # How long a run may go without a result before it is given up on (the game hung).
    [int]$StallMinutes = 10
)

$ErrorActionPreference = "Stop"
Import-Module (Join-Path $PSScriptRoot "MRFTest.psm1") -Force
$settings = Import-MRFConfig -Overrides $Config
$cases = Get-MRFCases

if ($Coverage) {
    $report = Get-MRFCoverage -Cases $cases
    Write-Host "$($report.Cases) cases for $($report.Rows) matrix rows and $($report.Api) exports, Papyrus functions, mod events and console commands"
    foreach ($row in $report.UncoveredRows) { Write-Host "   no case for: $row" -ForegroundColor Red }
    foreach ($entry in $report.UncoveredApi) { Write-Host "   no case for: $entry" -ForegroundColor Red }
    foreach ($case in $report.UnknownRows) { Write-Host "   names no row: $case" -ForegroundColor Red }
    $problems = $report.UncoveredRows.Count + $report.UncoveredApi.Count + $report.UnknownRows.Count
    if (-not $problems) { Write-Host "   every row and every API entry has a case" -ForegroundColor Green }
    exit [int]($problems -gt 0)
}

$selected = @($cases | Where-Object {
        $case = $_
        (-not $Name.Count -or ($Name | Where-Object { $case.Name -like $_ })) -and (-not $Scene.Count -or $case.Scene -in $Scene)
    })
if (-not $selected.Count) { throw "No case matches" }

$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$folder = Join-Path $settings.ResultsFolder $stamp
New-Item -ItemType Directory -Force -Path $folder | Out-Null
$results = [System.Collections.Generic.List[object]]::new()
$backup = $null
$casesFile = Join-Path $settings.CommandFolder "cases.txt"

function Read-MRFCasesFile {
    if (-not (Test-Path $casesFile)) { return @() }
    $stream = [IO.File]::Open($casesFile, "Open", "Read", "ReadWrite")
    try { return @((New-Object IO.StreamReader($stream)).ReadToEnd() -split "`r?`n" | Where-Object { $_ }) } finally { $stream.Dispose() }
}

try {
    if (-not $Attach) {
        if (Test-MRFGameRunning) { throw "The game is running; close it or pass -Attach" }
        $backup = Install-MRFTest
        Write-Host "Profile backed up to $backup"
        Start-MRFGame
    } elseif (-not (Test-MRFGameRunning)) {
        throw "-Attach needs the game running with MRFTest loaded"
    }
    $logStart = Get-MRFLogCount

    # The plugin runs the cases on a thread of its own and writes each result to cases.txt as it is done. The first
    # run turns god mode on; an attached game keeps what it has.
    $started = Invoke-MRF -Command ("runcases {0}|{1}|{2}" -f ($Name -join ","), ($Scene -join ","), [int](-not $Attach))
    if ($started -notmatch "runcases: \d+ cases") { throw "The plugin did not start the run: $started" }
    $seen = 0
    $isDone = $false
    $scene = $null
    $lastProgress = Get-Date
    while (-not $isDone) {
        $lines = @(Read-MRFCasesFile)
        for (; $seen -lt $lines.Count; $seen++) {
            $line = $lines[$seen]
            $lastProgress = Get-Date
            if ($line.StartsWith("@scene`t")) {
                $fields = $line -split "`t", 3
                $scene = $fields[1]
                Write-Host "== $scene"
                Write-Host "   $($fields[2])"
            } elseif ($line.StartsWith("@case`t")) {
                $result = ConvertFrom-MRFCaseLine $line
                if ($result.Scene -ne $scene) { $scene = $result.Scene; Write-Host "== $scene" }
                $results.Add($result)
                $color = @{ pass = "Green"; fail = "Red"; skip = "Yellow"; info = "Cyan" }[$result.Status]
                Write-Host ("   {0,-26} {1,-4} {2}" -f $result.Name, $result.Status, ($result.Detail -split "`n")[0]) -ForegroundColor $color
            } elseif ($line.StartsWith("@done")) {
                $isDone = $true
            } elseif ($line.StartsWith("@error")) {
                Write-Warning $line
            }
        }
        if ($isDone) { break }
        if (-not (Test-MRFGameRunning)) {
            $next = $selected | Where-Object { $_.Name -notin $results.Name } | Select-Object -First 1
            if ($next) { $results.Add([pscustomobject]@{ Name = $next.Name; Row = $next.Row; Scene = $next.Scene; Status = "fail"; Seconds = 0; Detail = "the game is gone (crash?)" }) }
            throw "The game stopped$(if ($next) { " during $($next.Name)" })"
        }
        if (((Get-Date) - $lastProgress).TotalMinutes -gt $StallMinutes) { throw "No result for $StallMinutes minutes: the game hung?" }
        Start-Sleep -Seconds 1
    }
    Get-MRFLogLines -After $logStart | Set-Content (Join-Path $folder "framework.log")
} finally {
    $table = @("| Case | Row | Scene | Result | Detail |", "| --- | --- | --- | --- | --- |")
    foreach ($entry in $results) {
        $detail = if ($entry.Status -eq "info") { "see $($entry.Name).txt" } else { ($entry.Detail -replace "\|", "/" -replace "`r?`n", " ") }
        $table += "| $($entry.Name) | $($entry.Row) | $($entry.Scene) | $($entry.Status) | $detail |"
        if ($entry.Status -eq "info") { Set-Content (Join-Path $folder "$($entry.Name).txt") $entry.Detail }
    }
    Set-Content (Join-Path $folder "results.md") $table
    $runLog = Join-Path $settings.CommandFolder "run.log"
    if (Test-Path $runLog) { Copy-Item $runLog (Join-Path $folder "run.log") }
    $counts = $results | Group-Object Status | ForEach-Object { "$($_.Count) $($_.Name)" }
    Write-Host "Results: $($counts -join ', ') -> $(Join-Path $folder 'results.md')"
    if ($backup -and $Keep) {
        Write-Host "The game keeps running; restore the instance with: Restore-MRFTest -Backup '$backup'"
    } elseif ($backup) {
        Stop-MRFGame
        Restore-MRFTest -Backup $backup
        Write-Host "Profile restored"
    }
}
