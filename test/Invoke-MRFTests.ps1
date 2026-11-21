<#
.SYNOPSIS
    Runs the MeshReloadFramework in-game cases (test/README.md) and writes a results table.
.DESCRIPTION
    Without -Attach: backs up the MO2 profile, deploys the built framework and the MRFTest plugin, starts the game
    through MO2, loads the configured save, runs the cases scene by scene, quits the game and restores the profile.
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
    # Cases to run, by name (wildcards allowed); all when empty.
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
    [switch]$Coverage
)

$ErrorActionPreference = "Stop"
Import-Module (Join-Path $PSScriptRoot "MRFTest.psm1") -Force
$settings = Import-MRFConfig -Overrides $Config
. (Join-Path $PSScriptRoot "MRFTest.cases.ps1")

if ($Coverage) {
    $report = Get-MRFCoverage -Cases $MRFCases
    Write-Host "$($report.Cases) cases for $($report.Rows) matrix rows and $($report.Api) exports, Papyrus functions, mod events and console commands"
    foreach ($row in $report.UncoveredRows) { Write-Host "   no case for: $row" -ForegroundColor Red }
    foreach ($entry in $report.UncoveredApi) { Write-Host "   no case for: $entry" -ForegroundColor Red }
    foreach ($case in $report.UnknownRows) { Write-Host "   names no row: $case" -ForegroundColor Red }
    $problems = $report.UncoveredRows.Count + $report.UncoveredApi.Count + $report.UnknownRows.Count
    if (-not $problems) { Write-Host "   every row and every API entry has a case" -ForegroundColor Green }
    exit [int]($problems -gt 0)
}

$selected = @($MRFCases | Where-Object {
        $case = $_
        (-not $Name.Count -or ($Name | Where-Object { $case.Name -like $_ })) -and (-not $Scene.Count -or $case.Scene -in $Scene)
    })
if (-not $selected.Count) { throw "No case matches" }

$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$folder = Join-Path $settings.ResultsFolder $stamp
New-Item -ItemType Directory -Force -Path $folder | Out-Null
$run = @{ Folder = $folder; UsedActors = @() }
$results = [System.Collections.Generic.List[object]]::new()
$backup = $null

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
    Invoke-MRF -Command @(@("console set gamehour to 12") + @(if (-not $Attach) { "console tgm" })) | Out-Null

    foreach ($sceneName in $MRFScenes.Keys) {
        $cases = @($selected | Where-Object { $_.Scene -eq $sceneName })
        if (-not $cases.Count) { continue }
        Write-Host "== $sceneName"
        if ($MRFScenes[$sceneName].Count) {
            $state = Enter-MRFScene -Commands $MRFScenes[$sceneName]
            Write-Host "   $state"
        }
        foreach ($case in $cases) {
            $started = Get-Date
            try {
                $result = & $case.Test $run | Select-Object -Last 1
                if (-not $result) { $result = New-MRFResult fail "the case returned nothing" }
            } catch {
                $result = New-MRFResult fail "error: $($_.Exception.Message) at $($_.InvocationInfo.ScriptLineNumber)"
                if (-not (Test-MRFGameRunning)) {
                    $results.Add([pscustomobject]@{ Name = $case.Name; Row = $case.Row; Scene = $sceneName; Status = "fail"; Seconds = 0; Detail = "the game is gone (crash?)" })
                    throw "The game stopped during $($case.Name)"
                }
            }
            $seconds = [int]((Get-Date) - $started).TotalSeconds
            $results.Add([pscustomobject]@{ Name = $case.Name; Row = $case.Row; Scene = $sceneName; Status = $result.Status; Seconds = $seconds; Detail = $result.Detail })
            $color = @{ pass = "Green"; fail = "Red"; skip = "Yellow"; info = "Cyan" }[$result.Status]
            $firstLine = ($result.Detail -split "`n")[0]
            Write-Host ("   {0,-26} {1,-4} {2}" -f $case.Name, $result.Status, $firstLine) -ForegroundColor $color
        }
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
