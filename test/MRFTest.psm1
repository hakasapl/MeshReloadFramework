# PowerShell side of the MeshReloadFramework in-game tests: sets an MO2 instance up for a run and restores it, starts and
# stops the game, talks to the MRFTest plugin through its command file, and checks the cases (test/plugin/Cases.cpp)
# against the README. The cases themselves are in the plugin. See test/README.md.

Set-StrictMode -Version Latest

$script:Config = $null

# ------------------------------------------------------------------------------------------------------------ config

function Import-MRFConfig {
    <#
    .SYNOPSIS
        Loads the run settings: MRFTest.config.psd1 next to this module (not in git), then the given overrides.
    #>
    param([hashtable]$Overrides = @{}, [string]$Path = (Join-Path $PSScriptRoot "MRFTest.config.psd1"))

    $settings = @{
        ModOrganizer   = ""                         # Path to ModOrganizer.exe.
        Instance       = ""                         # The MO2 instance folder (holds mods\ and profiles\).
        InstanceName   = ""                         # The instance's name for moshortcut:// (empty for a portable one).
        Profile        = "Default"
        Executable     = "SKSE"                     # The MO2 executable entry that starts the game through SKSE.
        FrameworkMod   = "MeshReloadFramework"      # The mod folder that holds the framework under test.
        TestMod        = "MRFTest"                  # A mod folder the run creates for the test plugin and removes.
        Save           = "MRFTest"                  # The save to load, by file name without extension (test\save's).
        BuildDir       = (Join-Path (Split-Path $PSScriptRoot -Parent) "buildRel")
        GameProcess    = "SkyrimSE"
        GameFolderName = "Skyrim Special Edition"   # Under Documents\My Games (GOG: "Skyrim Special Edition GOG").
        CommandFolder  = ""                         # Default: Documents\My Games\<GameFolderName>\SKSE\MRFTest.
        ResultsFolder  = (Join-Path $PSScriptRoot "results")
    }
    if (Test-Path $Path) {
        $file = Import-PowerShellDataFile $Path
        foreach ($key in $file.Keys) { $settings[$key] = $file[$key] }
    }
    foreach ($key in $Overrides.Keys) { $settings[$key] = $Overrides[$key] }
    $documents = [Environment]::GetFolderPath("MyDocuments")
    $settings.SKSEFolder = Join-Path $documents "My Games\$($settings.GameFolderName)\SKSE"
    if (-not $settings.CommandFolder) { $settings.CommandFolder = Join-Path $settings.SKSEFolder "MRFTest" }
    $script:Config = [pscustomobject]$settings
    return $script:Config
}

function Get-MRFConfig {
    if (-not $script:Config) { Import-MRFConfig | Out-Null }
    return $script:Config
}

# ------------------------------------------------------------------------------------------------------------ channel

function Get-MRFResultsText {
    $file = Join-Path (Get-MRFConfig).CommandFolder "results.txt"
    if (-not (Test-Path $file)) { return "" }
    $stream = [IO.File]::Open($file, "Open", "Read", "ReadWrite")
    try { return (New-Object IO.StreamReader($stream)).ReadToEnd() } finally { $stream.Dispose() }
}

function Test-MRFGameRunning {
    return [bool](Get-Process (Get-MRFConfig).GameProcess -ErrorAction SilentlyContinue)
}

function Invoke-MRF {
    <#
    .SYNOPSIS
        Sends command lines to the plugin, which runs them in one frame, and returns what they printed.
    #>
    param([Parameter(Mandatory)][string[]]$Command, [int]$TimeoutSeconds = 60)

    $folder = (Get-MRFConfig).CommandFolder
    $start = (Get-MRFResultsText).Length
    $temp = Join-Path $folder "commands.tmp"
    [IO.File]::WriteAllText($temp, ($Command -join "`n"))
    Move-Item $temp (Join-Path $folder "commands.txt") -Force
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $deadline) {
        $text = Get-MRFResultsText
        if ($text.Length -gt $start) {
            $new = $text.Substring($start)
            $end = $new.IndexOf("@done")
            if ($end -ge 0) { return $new.Substring(0, $end).TrimEnd() }
        }
        if (-not (Test-MRFGameRunning)) { throw "The game is not running" }
        Start-Sleep -Milliseconds 100
    }
    throw "No answer to '$($Command[0])' within $TimeoutSeconds s"
}

function Wait-MRFMarker {
    param([Parameter(Mandatory)][string]$Marker, [int]$TimeoutSeconds = 180, [int]$From = 0)
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $deadline) {
        $text = Get-MRFResultsText
        if ($text.Length -gt $From -and $text.Substring($From).Contains($Marker)) { return $true }
        if (-not (Test-MRFGameRunning) -and $From -gt 0) { return $false }
        Start-Sleep -Milliseconds 500
    }
    return $false
}

function Get-MRFProbe {
    <# What one probe printed, without the echoed command line. #>
    param([Parameter(Mandatory)][string]$Probe)
    $text = Invoke-MRF -Command "probe $Probe"
    return (@($text -split "`r?`n" | Where-Object { $_ -and -not $_.StartsWith("> ") }) -join "`n")
}

function Get-MRFProbeLines {
    param([Parameter(Mandatory)][string]$Probe)
    return @((Get-MRFProbe $Probe) -split "`n" | Where-Object { $_ })
}

function Get-MRFLogPath {
    return Join-Path (Get-MRFConfig).SKSEFolder "MeshReloadFramework.log"
}

function Get-MRFLogCount {
    $log = Get-MRFLogPath
    if (-not (Test-Path $log)) { return 0 }
    return @(Get-Content $log).Count
}

function Get-MRFLogLines {
    <# The framework's log lines written after line -After (a count from Get-MRFLogCount). #>
    param([int]$After = 0)
    $log = Get-MRFLogPath
    if (-not (Test-Path $log)) { return @() }
    return @(Get-Content $log | Select-Object -Skip $After)
}

# ------------------------------------------------------------------------------------------------------------ instance

function Get-MRFSaveFolder {
    <# Where the game reads its saves: the profile's own folder when MO2 keeps local saves, else the game's. #>
    $config = Get-MRFConfig
    $profileFolder = Join-Path $config.Instance "profiles\$($config.Profile)"
    $settings = Join-Path $profileFolder "settings.ini"
    if ((Test-Path $settings) -and (Select-String -Path $settings -Pattern "^\s*LocalSaves\s*=\s*true" -Quiet)) {
        return Join-Path $profileFolder "saves"
    }
    return Join-Path ([Environment]::GetFolderPath("MyDocuments")) "My Games\$($config.GameFolderName)\Saves"
}

function Close-MRFModOrganizer {
    # MO2 writes its lists back when it exits, so they are only edited with it closed.
    $mo2 = Get-Process ModOrganizer -ErrorAction SilentlyContinue
    if ($mo2) {
        [void]$mo2.CloseMainWindow()
        if (-not $mo2.WaitForExit(30000)) { throw "Mod Organizer did not close" }
    }
}

function Install-MRFTest {
    <#
    .SYNOPSIS
        Backs up the profile and the framework mod's plugin folder, deploys the built framework and test plugin, with
        the framework's Papyrus script in the test mod, and enables both. The test mod also gets the loose mesh the watch
        cases watch, from the copy an earlier run kept: the game loads only loose files it had at startup. The save the
        run loads goes into the saves folder from test\save, when it is one of the repo's. Returns the backup folder for
        Restore-MRFTest.
    #>
    $config = Get-MRFConfig
    foreach ($required in "ModOrganizer", "Instance", "Save") {
        if (-not $config.$required) { throw "Set $required in test\MRFTest.config.psd1 (see MRFTest.config.example.psd1)" }
    }
    $plugin = Join-Path $config.BuildDir "test\plugin\MRFTest.dll"
    $framework = Join-Path $config.BuildDir "MeshReloadFramework.dll"
    foreach ($file in $plugin, $framework) {
        if (-not (Test-Path $file)) { throw "$file is missing: configure with -DMRF_BUILD_TESTS=ON and build" }
    }
    $papyrusScript = Join-Path $PSScriptRoot "..\papyrus\Scripts\MeshReloadFramework.pex"
    if (-not (Test-Path $papyrusScript)) { throw "$papyrusScript is missing: run buildPapyrus.ps1" }
    Close-MRFModOrganizer

    $profileFolder = Join-Path $config.Instance "profiles\$($config.Profile)"
    $backup = Join-Path ([IO.Path]::GetTempPath()) ("MRFTest-backup-" + (Get-Date -Format "yyyyMMdd-HHmmss"))
    New-Item -ItemType Directory -Path (Join-Path $backup "profile"), (Join-Path $backup "framework") | Out-Null
    Get-ChildItem $profileFolder -File | Copy-Item -Destination (Join-Path $backup "profile")
    $frameworkPlugins = Join-Path $config.Instance "mods\$($config.FrameworkMod)\SKSE\Plugins"
    if (Test-Path $frameworkPlugins) {
        Get-ChildItem $frameworkPlugins -File | Copy-Item -Destination (Join-Path $backup "framework")
    }

    New-Item -ItemType Directory -Force -Path $frameworkPlugins | Out-Null
    Copy-Item $framework $frameworkPlugins -Force
    $pdb = [IO.Path]::ChangeExtension($framework, ".pdb")
    if (Test-Path $pdb) { Copy-Item $pdb $frameworkPlugins -Force }
    $testMod = Join-Path $config.Instance "mods\$($config.TestMod)"
    New-Item -ItemType Directory -Force -Path (Join-Path $testMod "SKSE\Plugins") | Out-Null
    Copy-Item $plugin (Join-Path $testMod "SKSE\Plugins") -Force
    # The framework's script goes with the test mod, which outranks the framework mod and is removed afterwards.
    New-Item -ItemType Directory -Force -Path (Join-Path $testMod "Scripts") | Out-Null
    Copy-Item $papyrusScript (Join-Path $testMod "Scripts") -Force
    $watched = Join-Path $config.CommandFolder "watch-startup.nif"
    if (Test-Path $watched) {
        New-Item -ItemType Directory -Force -Path (Join-Path $testMod "meshes\mrftest") | Out-Null
        Copy-Item $watched (Join-Path $testMod "meshes\mrftest\watch.nif") -Force
    }
    if (-not (Test-Path (Join-Path $testMod "meta.ini"))) { Set-Content (Join-Path $testMod "meta.ini") "[General]" }

    # The repo's copy of the save, fresh each run: the game's autosaves rotate the files in the saves folder.
    $saves = Get-MRFSaveFolder
    New-Item -ItemType Directory -Force -Path $saves, (Join-Path $backup "saves") | Out-Null
    foreach ($file in @(Get-ChildItem (Join-Path $PSScriptRoot "save") -File -ErrorAction SilentlyContinue |
                Where-Object { $_.BaseName -eq $config.Save })) {
        $target = Join-Path $saves $file.Name
        if (Test-Path $target) { Copy-Item $target (Join-Path $backup "saves") } else { Add-Content (Join-Path $backup "saves-added.txt") $target }
        Copy-Item $file.FullName $target -Force
    }

    # The folders the overwrite has: those a case's loose file leaves empty there go at the restore.
    $overwrite = Join-Path $config.Instance "overwrite"
    @(Get-ChildItem $overwrite -Recurse -Directory -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName }) |
        Set-Content (Join-Path $backup "overwrite-folders.txt")

    # modlist.txt lists the highest priority first, after a comment line.
    $modlist = Join-Path $profileFolder "modlist.txt"
    $lines = @(Get-Content $modlist | Where-Object { $_ -ne "+$($config.TestMod)" -and $_ -ne "-$($config.TestMod)" })
    $lines = @($lines | ForEach-Object { if ($_ -eq "-$($config.FrameworkMod)") { "+$($config.FrameworkMod)" } else { $_ } })
    $head = if ($lines.Count -and $lines[0].StartsWith("#")) { 1 } else { 0 }
    $added = @("+$($config.TestMod)")
    if ($lines -notcontains "+$($config.FrameworkMod)") { $added += "+$($config.FrameworkMod)" }
    $lines = @($lines | Select-Object -First $head) + $added + @($lines | Select-Object -Skip $head)
    Set-Content -Path $modlist -Value $lines -Encoding UTF8
    return $backup
}

function Restore-MRFTest {
    <# Puts the profile and the framework mod's plugin folder back as Install-MRFTest found them, removes the test mod. #>
    param([Parameter(Mandatory)][string]$Backup)
    $config = Get-MRFConfig
    Close-MRFModOrganizer
    $profileFolder = Join-Path $config.Instance "profiles\$($config.Profile)"
    Get-ChildItem (Join-Path $Backup "profile") -File | Copy-Item -Destination $profileFolder -Force
    $frameworkPlugins = Join-Path $config.Instance "mods\$($config.FrameworkMod)\SKSE\Plugins"
    $saved = @(Get-ChildItem (Join-Path $Backup "framework") -File)
    if ($saved.Count) { $saved | Copy-Item -Destination $frameworkPlugins -Force }
    $testMod = Join-Path $config.Instance "mods\$($config.TestMod)"
    if (Test-Path $testMod) { Remove-Item -LiteralPath $testMod -Recurse -Force }
    $added = Join-Path $Backup "saves-added.txt"
    if (Test-Path $added) { Get-Content $added | ForEach-Object { Remove-Item -LiteralPath $_ -ErrorAction SilentlyContinue } }
    $replaced = @(Get-ChildItem (Join-Path $Backup "saves") -File -ErrorAction SilentlyContinue)
    if ($replaced.Count) { $replaced | Copy-Item -Destination (Get-MRFSaveFolder) -Force }
    $folders = Join-Path $Backup "overwrite-folders.txt"
    if (Test-Path $folders) {
        $before = @(Get-Content $folders)
        Get-ChildItem (Join-Path $config.Instance "overwrite") -Recurse -Directory -ErrorAction SilentlyContinue |
            Sort-Object { $_.FullName.Length } -Descending |
            Where-Object { $before -notcontains $_.FullName -and -not (Get-ChildItem $_.FullName -Force) } |
            ForEach-Object { Remove-Item -LiteralPath $_.FullName }
    }
}

function Start-MRFGame {
    <# Starts the game through MO2, waits for the data and loads the configured save (-NoLoad: stays at the main menu). #>
    param([int]$TimeoutSeconds = 300, [switch]$NoLoad)
    $config = Get-MRFConfig
    New-Item -ItemType Directory -Force -Path $config.CommandFolder | Out-Null
    Remove-Item (Join-Path $config.CommandFolder "results.txt") -ErrorAction SilentlyContinue
    $shortcut = "moshortcut://$($config.InstanceName):$($config.Executable)"
    Start-Process $config.ModOrganizer -ArgumentList @("-p", "`"$($config.Profile)`"", "`"$shortcut`"")
    if (-not (Wait-MRFMarker -Marker "@dataLoaded" -TimeoutSeconds $TimeoutSeconds)) { throw "The game did not load its data" }
    Start-Sleep -Seconds 4
    if ($NoLoad) { return }
    $from = (Get-MRFResultsText).Length
    Invoke-MRF -Command "load $($config.Save)" -TimeoutSeconds 30 | Out-Null
    if (-not (Wait-MRFMarker -Marker "@postLoadGame" -From $from -TimeoutSeconds $TimeoutSeconds)) { throw "The save did not load" }
    Start-Sleep -Seconds 5
}

function New-MRFSave {
    <#
    .SYNOPSIS
        Makes the runs' save and puts it in test\save, in place of the one there: from the main menu (Start-MRFGame
        -NoLoad), the new game's player goes to the cell's marker (coc) and the game is saved there under the name.
    #>
    param([string]$Cell = "WhiterunOrigin", [string]$Name = (Get-MRFConfig).Save, [int]$TimeoutSeconds = 120)
    Invoke-MRF -Command "console coc $Cell" | Out-Null
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-MRFProbe "state") -notmatch "cell (?!00000000)[0-9A-F]{8} .* 3D True") {
        if ((Get-Date) -gt $deadline) { throw "The player did not get to $Cell within $TimeoutSeconds s" }
        Start-Sleep -Seconds 1
    }
    Start-Sleep -Seconds 10 # The cell's actors and havok settle.
    $saves = Get-MRFSaveFolder
    $since = Get-Date
    Invoke-MRF -Command "console save $Name" | Out-Null
    $files = @("$Name.ess", "$Name.skse") | ForEach-Object { Join-Path $saves $_ }
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while (@($files | Where-Object { -not (Test-Path $_) -or (Get-Item $_).LastWriteTime -lt $since.AddSeconds(-1) }).Count) {
        if ((Get-Date) -gt $deadline) { throw "The game did not write $Name within $TimeoutSeconds s" }
        Start-Sleep -Seconds 1
    }
    Start-Sleep -Seconds 2 # Done writing.
    $repo = Join-Path $PSScriptRoot "save"
    New-Item -ItemType Directory -Force -Path $repo | Out-Null
    $files | Copy-Item -Destination $repo -Force
    return @($files | ForEach-Object { Join-Path $repo (Split-Path $_ -Leaf) })
}

function Stop-MRFGame {
    $config = Get-MRFConfig
    $game = Get-Process $config.GameProcess -ErrorAction SilentlyContinue
    if (-not $game) { return }
    try { Invoke-MRF -Command "console qqq" -TimeoutSeconds 10 | Out-Null } catch { Write-Verbose "qqq: $_" }
    if (-not $game.WaitForExit(60000)) { $game | Stop-Process -Force }
    Start-Sleep -Seconds 2
}

# ------------------------------------------------------------------------------------------------------------ cases

function Get-MRFCases {
    <#
    .SYNOPSIS
        The cases the plugin runs, in order, as test/plugin/Cases.cpp lists them: Name, Row, Scene, Covers. Needs no game.
    #>
    param([string]$Path = (Join-Path $PSScriptRoot "plugin\Cases.cpp"))
    $unescape = { param($text) $text -replace '\\(.)', '$1' }
    $literal = '"((?:[^"\\]|\\.)*)"'
    return @(Get-Content $Path -Encoding UTF8 | ForEach-Object {
            if ($_ -match "^\s*\{$literal, $literal, $literal, \{(.*?)\}, \w+\},\s*$") {
                $name = & $unescape $Matches[1]
                $row = & $unescape $Matches[2]
                $scene = & $unescape $Matches[3]
                $covers = @([regex]::Matches($Matches[4], $literal) | ForEach-Object { & $unescape $_.Groups[1].Value })
                [pscustomobject]@{ Name = $name; Row = $row; Scene = $scene; Covers = $covers }
            }
        })
}

function ConvertFrom-MRFCaseLine {
    <# A result line of MRFTest\cases.txt ("@case" and tab-separated fields, the detail escaped) as an object. #>
    param([Parameter(Mandatory)][string]$Line)
    $fields = $Line -split "`t", 7
    if ($fields.Count -lt 7 -or $fields[0] -ne "@case") { return $null }
    $detail = [regex]::Replace($fields[6], '\\(.)', { param($m) switch ($m.Groups[1].Value) { "n" { "`n" } "t" { "`t" } default { $m.Groups[1].Value } } })
    return [pscustomobject]@{ Name = $fields[1]; Row = $fields[2]; Scene = $fields[3]; Status = $fields[4]; Seconds = [int]$fields[5]; Detail = $detail }
}

function Get-MRFCoverage {
    <#
    .SYNOPSIS
        Checks the cases (Get-MRFCases) against README.md: every row of the reload matrix needs a case whose Row it starts
        with, but a row marked 🔴 (not reloaded, so nothing to test), and
        every export, Papyrus function, mod event and console command the README's tables list (the first cell of a row
        under Exports, Papyrus and Console) needs a case whose Row or Covers names it. Every case's Row, and each name in
        its Covers, has to start a matrix row, name an export, a function of the Papyrus script, a mod event or a form of
        the console command, be "(audit)" or be "Not in the table: <item>" for an item the notes of the matrix's section
        name (its text outside the table).
        Needs no game.
    #>
    param(
        [Parameter(Mandatory)][object[]]$Cases,
        [string]$Readme = (Join-Path $PSScriptRoot "..\README.md")
    )
    $text = Get-Content $Readme -Raw -Encoding UTF8
    # Matrix rows: a status cell that is a status mark, not text.
    $matrix = @([regex]::Matches($text, '(?m)^\| (.+?) \| ([^\x00-\x7F]+) \|'))
    $rows = @($matrix | ForEach-Object { $_.Groups[1].Value })
    # A row the framework does not reload has nothing to test.
    $notReloaded = [char]::ConvertFromUtf32(0x1F534)
    $testedRows = @($matrix | Where-Object { $_.Groups[2].Value.Trim() -ne $notReloaded } | ForEach-Object { $_.Groups[1].Value })
    # MRF_ReloadMesh, MeshReloadFramework.MRF_ReloadMesh (case-sensitive: not MeshReloadFramework.dll), and the console
    # command's forms in backticks: `mrf`, `mrf base`, `mrf <path> watch`.
    $exports = @([regex]::Matches($text, 'MRF_\w+|MeshReloadFramework\.[A-Z]\w+|(?<=`)mrf(?: [^`]+)?(?=`)') | ForEach-Object { $_.Value } | Select-Object -Unique)
    # The notes: the text of the matrix's section outside the table.
    $section = if ($text -match '(?s)\n## What is reloaded(.+?)\r?\n## ') { $Matches[1] } else { "" }
    $notInTable = ($section -split "\r?\n" | Where-Object { $_ -notmatch '^\|' }) -join "`n"
    $startsRow = { param($row) @($rows | Where-Object { $_.StartsWith($row, [StringComparison]::OrdinalIgnoreCase) }).Count -gt 0 }
    $uncovered = @($testedRows | Where-Object {
            $matrixRow = $_
            -not @($Cases | Where-Object { $matrixRow.StartsWith($_.Row, [StringComparison]::OrdinalIgnoreCase) }).Count
        })
    $isKnown = {
        param($row)
        $item = if ($row -like "Not in the table: *") { $row.Substring(18) } else { $null }
        $row -eq "(audit)" -or $row -in $exports -or ($item -and $notInTable.IndexOf($item, [StringComparison]::OrdinalIgnoreCase) -ge 0) -or (& $startsRow $row)
    }
    $covers = { param($case) @($case.Covers) }
    $unknown = @(foreach ($case in $Cases) {
            foreach ($row in @($case.Row) + (& $covers $case)) {
                if (-not (& $isKnown $row)) { "$($case.Name): $row" }
            }
        })

    # The API: the first cell of each table row between Exports and the reload matrix's section.
    $apiText = if ($text -match '(?s)\n## Exports(.+?)\n## What is reloaded') { $Matches[1] } else { "" }
    $api = @([regex]::Matches($apiText, '(?m)^\| ([^|]+?) \|') | ForEach-Object {
            $cell = $_.Groups[1].Value
            if ($cell -match 'MeshReloadFramework\.(MRF_\w+)\(') { "MeshReloadFramework.$($Matches[1])" }
            elseif ($cell -match '(MRF_\w+)\(') { $Matches[1] }
            elseif ($cell -match '^`(MRF_\w+)`$') { $Matches[1] }
            elseif ($cell -match '^`(mrf[^`]*)`$') { $Matches[1] }
        } | Select-Object -Unique)
    $named = @($Cases | ForEach-Object { $_.Row; & $covers $_ })
    $uncoveredApi = @($api | Where-Object { $_ -notin $named })
    return [pscustomobject]@{
        Rows = $rows.Count; Cases = $Cases.Count; UncoveredRows = $uncovered; UnknownRows = $unknown
        Api = $api.Count; UncoveredApi = $uncoveredApi
    }
}

Export-ModuleMember -Function *
