# PowerShell side of the MeshReloadFramework in-game tests: drives the MRFTest plugin through its command file, sets an
# MO2 instance up for a run and restores it, and holds the helpers the cases share. See test/README.md.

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
        Save           = ""                         # The save to load, by file name without extension.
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

# ------------------------------------------------------------------------------------------------------------ input

if (-not ("MRFInput" -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class MRFInput {
    [StructLayout(LayoutKind.Sequential)]
    public struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
    [StructLayout(LayoutKind.Sequential)]
    public struct MOUSEINPUT { public int dx; public int dy; public uint mouseData; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
    [StructLayout(LayoutKind.Explicit)]
    public struct UNION { [FieldOffset(0)] public KEYBDINPUT ki; [FieldOffset(0)] public MOUSEINPUT mi; [FieldOffset(24)] public long pad; }
    [StructLayout(LayoutKind.Sequential)]
    public struct INPUT { public uint type; public UNION u; }
    [DllImport("user32.dll", SetLastError = true)] static extern uint SendInput(uint n, INPUT[] inputs, int size);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int command);
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    public static uint Key(ushort scan, bool up) {
        var input = new INPUT { type = 1 };
        input.u.ki.wScan = scan;
        input.u.ki.dwFlags = 0x0008u | (up ? 0x0002u : 0u);
        return SendInput(1, new[] { input }, Marshal.SizeOf(typeof(INPUT)));
    }
    public static uint Mouse(uint flags) {
        var input = new INPUT { type = 0 };
        input.u.mi.dwFlags = flags;
        return SendInput(1, new[] { input }, Marshal.SizeOf(typeof(INPUT)));
    }
}
'@
}

function Test-MRFGameForeground {
    $game = Get-Process (Get-MRFConfig).GameProcess -ErrorAction SilentlyContinue
    if (-not $game) { return $false }
    $id = [uint32]0
    [void][MRFInput]::GetWindowThreadProcessId([MRFInput]::GetForegroundWindow(), [ref]$id)
    return $id -eq $game.Id
}

function Send-MRFButton {
    <#
    .SYNOPSIS
        Presses a control through the game's own input queue (the test plugin's "button"), which needs no window focus:
        a press, a hold, then a release. The user event is the control's name, e.g. "Ready Weapon", "Forward" or
        "Left Attack/Block"; the id is its DirectInput scan code (or the mouse button).
    #>
    param(
        [Parameter(Mandatory)][string]$UserEvent,
        [Parameter(Mandatory)][int]$Id,
        [ValidateSet("keyboard", "mouse")][string]$Device = "keyboard",
        [int]$HoldMilliseconds = 100,
        [switch]$NoRelease
    )
    Invoke-MRF -Command "button $Device|$Id|1|0|$UserEvent" | Out-Null
    if ($NoRelease) { return }
    Start-Sleep -Milliseconds $HoldMilliseconds
    Invoke-MRF -Command "button $Device|$Id|0|$($HoldMilliseconds / 1000)|$UserEvent" | Out-Null
}

function Show-MRFGame {
    <#
    .SYNOPSIS
        Brings the game window to the front for the cases that need real input; returns whether it is in front.
        Windows only lets a process take the foreground right after input, so an Alt press precedes the request.
    #>
    if (Test-MRFGameForeground) { return $true }
    $game = Get-Process (Get-MRFConfig).GameProcess -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $game -or $game.MainWindowHandle -eq [IntPtr]::Zero) { return $false }
    [MRFInput]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero)
    [MRFInput]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero)
    [void][MRFInput]::ShowWindow($game.MainWindowHandle, 9)
    [void][MRFInput]::SetForegroundWindow($game.MainWindowHandle)
    Start-Sleep -Milliseconds 500
    return Test-MRFGameForeground
}

function Send-MRFKey {
    <# Presses a key by DirectInput scan code (R = 0x13, W = 0x11), only while the game has the focus. #>
    param([Parameter(Mandatory)][int]$Scan, [int]$HoldMilliseconds = 80)
    if (-not (Show-MRFGame)) { throw "Input needs the game window in the foreground" }
    [void][MRFInput]::Key([uint16]$Scan, $false)
    Start-Sleep -Milliseconds $HoldMilliseconds
    [void][MRFInput]::Key([uint16]$Scan, $true)
}

function Set-MRFMouseButton {
    param([ValidateSet("Left", "Right")][string]$Button = "Left", [switch]$Up)
    if (-not $Up -and -not (Show-MRFGame)) { throw "Input needs the game window in the foreground" }
    $flags = @{ "LeftFalse" = 0x2; "LeftTrue" = 0x4; "RightFalse" = 0x8; "RightTrue" = 0x10 }["$Button$([bool]$Up)"]
    [void][MRFInput]::Mouse([uint32]$flags)
}

# ------------------------------------------------------------------------------------------------------------ instance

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
        cases watch, from the copy an earlier run kept: the game loads only loose files it had at startup. Returns the
        backup folder for Restore-MRFTest.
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
    <# Starts the game through MO2, waits for the data and loads the configured save. #>
    param([int]$TimeoutSeconds = 300)
    $config = Get-MRFConfig
    New-Item -ItemType Directory -Force -Path $config.CommandFolder | Out-Null
    Remove-Item (Join-Path $config.CommandFolder "results.txt") -ErrorAction SilentlyContinue
    $shortcut = "moshortcut://$($config.InstanceName):$($config.Executable)"
    Start-Process $config.ModOrganizer -ArgumentList @("-p", "`"$($config.Profile)`"", "`"$shortcut`"")
    if (-not (Wait-MRFMarker -Marker "@dataLoaded" -TimeoutSeconds $TimeoutSeconds)) { throw "The game did not load its data" }
    Start-Sleep -Seconds 4
    $from = (Get-MRFResultsText).Length
    Invoke-MRF -Command "load $($config.Save)" -TimeoutSeconds 30 | Out-Null
    if (-not (Wait-MRFMarker -Marker "@postLoadGame" -From $from -TimeoutSeconds $TimeoutSeconds)) { throw "The save did not load" }
    Start-Sleep -Seconds 5
}

function Stop-MRFGame {
    $config = Get-MRFConfig
    $game = Get-Process $config.GameProcess -ErrorAction SilentlyContinue
    if (-not $game) { return }
    try { Invoke-MRF -Command "console qqq" -TimeoutSeconds 10 | Out-Null } catch { Write-Verbose "qqq: $_" }
    if (-not $game.WaitForExit(60000)) { $game | Stop-Process -Force }
    Start-Sleep -Seconds 2
}

# ------------------------------------------------------------------------------------------------------------ checks

# The default replacement: a vanilla mesh whose tree is easy to recognize (IceMesh shapes under FrostBarrier01).
$script:Replacement = "meshes\magic\frostbarrier01.nif"

function Get-MRFReplacement { return $script:Replacement }

function New-MRFResult {
    <# A case's outcome: pass, fail, skip (nothing to test here; the detail says why) or info (a report, no verdict). #>
    param([Parameter(Mandatory)][ValidateSet("pass", "fail", "skip", "info")][string]$Status, [string]$Detail = "")
    return [pscustomobject]@{ Status = $Status; Detail = $Detail }
}

function ConvertTo-MRFContent {
    # Probe text without object addresses and in no particular order, to compare what two loads show.
    param([string]$Text)
    $lines = ($Text -replace "0x[0-9a-fA-F]+", "" -replace "[0-9a-fA-F]{12,16}", "") -split "`n"
    return (@($lines | Sort-Object) -join "`n")
}

function Wait-MRFProbe {
    <# Repeats a probe until the test passes on its output, and returns the output (or $null on a timeout). #>
    param(
        [Parameter(Mandatory)][string]$Probe,
        [Parameter(Mandatory)][scriptblock]$Until,
        [double]$TimeoutSeconds = 6
    )
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    do {
        $text = Get-MRFProbe $Probe
        if (& $Until $text) { return $text }
        Start-Sleep -Milliseconds 400
    } while ((Get-Date) -lt $deadline)
    return $null
}

function Invoke-MRFServe {
    <#
    .SYNOPSIS
        Serves each path with the source's bytes (a path or "file:" + a local file), or with its own source from
        -SourceMap, then runs the reload commands.
    #>
    param([Parameter(Mandatory)][string[]]$Path, [string]$Source = $script:Replacement, [string[]]$Reload = @(), [hashtable]$SourceMap = @{})
    $lines = foreach ($each in $Path) {
        $from = if ($SourceMap.ContainsKey($each)) { $SourceMap[$each] } else { $Source }
        if ($from.StartsWith("file:")) { "servefile $each|$($from.Substring(5))" } else { "serve $each|$from" }
    }
    $reloads = if ($Reload.Count) { $Reload } else { @($Path | ForEach-Object { "mesh $_" }) }
    $text = Invoke-MRF -Command (@($lines) + $reloads)
    if ($text -match "cannot read") { throw "Serving failed: $text" }
    return $text
}

function Invoke-MRFRestore {
    param([Parameter(Mandatory)][string[]]$Path, [string[]]$Reload = @())
    $reloads = if ($Reload.Count) { $Reload } else { @($Path | ForEach-Object { "mesh $_" }) }
    return Invoke-MRF -Command (@($Path | ForEach-Object { "restore $_" }) + $reloads)
}

function Get-MRFCoverage {
    <#
    .SYNOPSIS
        Checks the cases against README.md: every row of the reload matrix needs a case whose Row it starts with, and
        every export, Papyrus function, mod event and console command the README's tables list (the first cell of a row
        under Exports, Papyrus and Console) needs a case whose Row or Covers names it. Every case's Row, and each name in
        its Covers, has to start a matrix row, name an export, a function of the Papyrus script, a mod event or a form of
        the console command, be "(audit)" or be "Not in the table: <item>" for an item the notes under the matrix name.
        Needs no game.
    #>
    param(
        [Parameter(Mandatory)][object[]]$Cases,
        [string]$Readme = (Join-Path $PSScriptRoot "..\README.md")
    )
    $text = Get-Content $Readme -Raw -Encoding UTF8
    # Matrix rows: a status cell that is a status mark, not text.
    $rows = @([regex]::Matches($text, '(?m)^\| (.+?) \| ([^\x00-\x7F]+) \|') | ForEach-Object { $_.Groups[1].Value })
    # MRF_ReloadMesh, MeshReloadFramework.MRF_ReloadMesh (case-sensitive: not MeshReloadFramework.dll), and the console
    # command's forms in backticks: `mrf`, `mrf base`, `mrf <path> watch`.
    $exports = @([regex]::Matches($text, 'MRF_\w+|MeshReloadFramework\.[A-Z]\w+|(?<=`)mrf(?: [^`]+)?(?=`)') | ForEach-Object { $_.Value } | Select-Object -Unique)
    # The notes between the matrix and the next section.
    $notInTable = if ($text -match '(?s)\r?\n\r?\n(Not in the table.+?)\r?\n## ') { $Matches[1] } else { "" }
    $startsRow = { param($row) @($rows | Where-Object { $_.StartsWith($row, [StringComparison]::OrdinalIgnoreCase) }).Count -gt 0 }
    $uncovered = @($rows | Where-Object {
            $matrixRow = $_
            -not @($Cases | Where-Object { $matrixRow.StartsWith($_.Row, [StringComparison]::OrdinalIgnoreCase) }).Count
        })
    $isKnown = {
        param($row)
        $item = if ($row -like "Not in the table: *") { $row.Substring(18) } else { $null }
        $row -eq "(audit)" -or $row -in $exports -or ($item -and $notInTable.IndexOf($item, [StringComparison]::OrdinalIgnoreCase) -ge 0) -or (& $startsRow $row)
    }
    $covers = { param($case) if ($case.ContainsKey("Covers")) { @($case.Covers) } else { @() } }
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

function Test-MRFSwap {
    <#
    .SYNOPSIS
        The common case: serves the paths with the replacement and reloads them; passes when the probe then shows the
        replacement and, once the original is served and reloaded again, no longer does.
    .PARAMETER Shows
        A test on the probe's output that is true while it shows the replacement. The default looks for the
        replacement's shapes; for "find" probes it is a count above zero.
    #>
    param(
        [Parameter(Mandatory)][string[]]$Path,
        [Parameter(Mandatory)][string]$Probe,
        [scriptblock]$Shows = { param($text) $text -match "IceMesh" -or $text -match "(3rd|1st) [1-9]" },
        [string]$Source = $script:Replacement,
        [string[]]$Reload = @(),
        [double]$TimeoutSeconds = 6
    )
    $before = Get-MRFProbe $Probe
    if (& $Shows $before) { return New-MRFResult fail "the probe shows the replacement before the swap: $before" }
    Invoke-MRFServe -Path $Path -Source $Source -Reload $Reload | Out-Null
    $after = Wait-MRFProbe -Probe $Probe -Until $Shows -TimeoutSeconds $TimeoutSeconds
    Invoke-MRFRestore -Path $Path -Reload $Reload | Out-Null
    $restored = Wait-MRFProbe -Probe $Probe -Until { param($text) -not (& $Shows $text) } -TimeoutSeconds $TimeoutSeconds
    if (-not $after) { return New-MRFResult fail "the reload did not show the replacement: $(Get-MRFProbe $Probe)" }
    if (-not $restored) { return New-MRFResult fail "the replacement showed, but reloading the original did not bring it back" }
    return New-MRFResult pass ($Path -join ", ")
}

function Test-MRFChange {
    <#
    .SYNOPSIS
        For probes that show content rather than the replacement's names: passes when the probe's content changes
        after the swap and comes back after the restore. -Pointers compares the addresses instead (LOD blocks).
    #>
    param(
        [Parameter(Mandatory)][string[]]$Path,
        [Parameter(Mandatory)][string]$Probe,
        [string]$Source = "",
        [string[]]$Reload = @(),
        [switch]$Pointers,
        [double]$TimeoutSeconds = 6,
        [hashtable]$SourceMap = @{}
    )
    if (-not $Source -and -not $SourceMap.Count) { throw "Test-MRFChange needs -Source or -SourceMap" }
    $key = if ($Pointers) { { param($text) $text } } else { { param($text) ConvertTo-MRFContent $text } }
    $before = & $key (Get-MRFProbe $Probe)
    Invoke-MRFServe -Path $Path -Source $Source -Reload $Reload -SourceMap $SourceMap | Out-Null
    $after = Wait-MRFProbe -Probe $Probe -Until { param($text) (& $key $text) -ne $before } -TimeoutSeconds $TimeoutSeconds
    Invoke-MRFRestore -Path $Path -Reload $Reload | Out-Null
    $restoredTest = if ($Pointers) { { param($text) $text -ne $after } } else { { param($text) (& $key $text) -eq $before } }
    $restored = Wait-MRFProbe -Probe $Probe -Until $restoredTest -TimeoutSeconds $TimeoutSeconds
    if (-not $after) { return New-MRFResult fail "the probe did not change: $before" }
    if (-not $restored) { return New-MRFResult fail "the probe changed, but did not come back after the restore" }
    return New-MRFResult pass ($Path -join ", ")
}

function ConvertTo-MRFMeshPath {
    param([string]$Model)
    $path = $Model.ToLower().Replace("/", "\")
    if ($path.StartsWith("data\")) { $path = $path.Substring(5) }
    if (-not $path.StartsWith("meshes\")) { $path = "meshes\" + $path }
    return $path
}

function Find-MRFReference {
    <#
    .SYNOPSIS
        The nearest references with 3D whose base has the form type (four capitals: STAT, MISC...) or whose model path
        holds the filter, nearest first: Id, Type, Base, Distance, Scale, Path (a meshes\ path).
    #>
    param([Parameter(Mandatory)][string]$Filter, [int]$Radius = 4096, [string]$Exclude = "", [int]$First = 1)
    $isType = $Filter -cmatch "^[A-Z_]{4}$"
    $rows = Get-MRFProbeLines "nearby $Radius|$Filter" | Where-Object { $_ -match "^\s+[0-9A-F]{8} " }
    $found = foreach ($row in $rows) {
        $parts = $row.Trim() -split " ", 6
        if ($parts.Count -lt 6 -or -not $parts[5]) { continue }
        if ($isType -and $parts[1] -cne $Filter) { continue }
        if ($Exclude -and $parts[5] -match $Exclude) { continue }
        [pscustomobject]@{
            Id = $parts[0]; Type = $parts[1]; Base = $parts[2]; Distance = [double]$parts[3].Substring(2)
            Scale = [double]$parts[4].Substring(2); Path = ConvertTo-MRFMeshPath $parts[5]
        }
    }
    return @($found | Sort-Object Distance | Select-Object -First $First)
}

function Get-MRFPartPaths {
    <# The biped part models a reference's "probe ref" (or "probe firstperson") lists. #>
    param([Parameter(Mandatory)][string]$Probe)
    return @(Get-MRFProbeLines $Probe | ForEach-Object { if ($_ -match "^\s+part (.+?) -> ") { ConvertTo-MRFMeshPath $Matches[1] } } |
        Select-Object -Unique)
}

function Get-MRFWeightPaths {
    <# A weighted model's two files (_0 and _1), or just the path. #>
    param([Parameter(Mandatory)][string]$Path)
    if ($Path -match "^(.*)_[01]\.nif$") { return @("$($Matches[1])_0.nif", "$($Matches[1])_1.nif") }
    return @($Path)
}

# ------------------------------------------------------------------------------------------------------------ scenes

function Get-MRFPlayerCell {
    # The player's exterior cell grid coordinates, from its position.
    $state = Get-MRFProbe "state"
    if ($state -notmatch "pos (-?\d+) (-?\d+) (-?\d+)") { return $null }
    return [pscustomobject]@{
        X = [math]::Floor([double]$Matches[1] / 4096); Y = [math]::Floor([double]$Matches[2] / 4096); State = $state
    }
}

function Enter-MRFScene {
    <# Runs a scene's commands and waits until the player stands in a loaded cell with 3D, plus a few seconds. #>
    param([Parameter(Mandatory)][string[]]$Commands, [int]$SettleSeconds = 8)
    $before = Get-MRFProbe "state"
    Invoke-MRF -Command $Commands | Out-Null
    $deadline = (Get-Date).AddSeconds(120)
    do {
        Start-Sleep -Seconds 2
        $state = Get-MRFProbe "state"
    } while ((Get-Date) -lt $deadline -and ($state -eq $before -or $state -notmatch "3D True"))
    Start-Sleep -Seconds $SettleSeconds
    return $state
}

Export-ModuleMember -Function *
