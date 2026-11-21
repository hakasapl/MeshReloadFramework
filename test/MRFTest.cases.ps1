# The in-game cases: at least one per row of the README's reload matrix, one per export, Papyrus function, mod event
# and console command its tables list, and one per model holder the engine sweep found. Dot-sourced by
# Invoke-MRFTests.ps1 after MRFTest.psm1 is imported.
#
# A case is a hashtable: Name, Row (the matrix row or API entry it backs), Covers (optional: the other API entries it
# exercises, such as the unwatch of a watch case), Scene (see $MRFScenes) and Test, a scriptblock that takes the run's
# shared hashtable and returns New-MRFResult. Cases pick their subjects near the player, skip when there
# is none, and put back what they change (served bytes, camera, time scale, equipment they added stays).

# Vanilla Skyrim.esm forms the cases use.
$MRFForms = @{
    Candlelight     = "00043324"
    Flames          = "00012FCD"
    Firebolt        = "0001C789"
    Healing         = "00012FCC"
    ConjureFamiliar = "000640B6"
    BoundSword      = "000211EB"
    IronSword       = "00012EB7"
    IronShield      = "00012EB6"
    IronHelmet      = "00012E4D"
    HuntingBow      = "00013985"
    IronArrow       = "0001397D"
    Hazard          = "00057A8C"   # A lasting fire hazard.
    Explosion       = "000439C0"
    SpiderWeb       = "000999E6"   # A destructible web whose stage model is preloaded.
    AuroraWeather   = "0010D9EC"
}

# The scenes, in the order they run. Town is where the save starts (the cases were written in Whiterun's market).
$MRFScenes = [ordered]@{
    Town   = @()
    Tundra = @("console cow tamriel 2 -4")      # Grass, trees, flora and LOD south-west of Whiterun.
    Coast  = @("console cow tamriel 10 30")     # Generated water and snowy statics on the north coast.
}

$MRFDirectInput = @{ R = 0x13; W = 0x11 }

# ------------------------------------------------------------------------------------------------------------ helpers

function Get-MRFActors {
    <# Loaded actors besides the player: Id, Npc, Name, Distance, IsHigh, Has3D, HasFace. #>
    param([int]$Radius = 4096)
    $rows = Get-MRFProbeLines "actors $Radius" | Where-Object { $_ -match "^\s+[0-9A-F]{8} npc " }
    $actors = foreach ($row in $rows) {
        if ($row -match "^\s+([0-9A-F]{8}) npc ([0-9A-F]{8}) (\S*) (.*?) d=(\d+) level (-?\d+) high (\w+) 3D (\w+) face (\S+)") {
            [pscustomobject]@{
                Id = $Matches[1]; Npc = $Matches[2]; File = $Matches[3]; Name = $Matches[4]; Distance = [int]$Matches[5]
                IsHigh = $Matches[7] -eq "True"; Has3D = $Matches[8] -eq "True"; HasFace = $Matches[9] -ne "null"
            }
        }
    }
    return @($actors | Sort-Object Distance)
}

function Select-MRFActor {
    <#
    .SYNOPSIS
        A nearby high-process actor with 3D and a face, other than the ones the run used up. -NeedsFacegen skips actors
        whose base is made at runtime (leveled ones), which have no facegen file.
    #>
    param([hashtable]$Run, [string]$Purpose, [switch]$NeedsFacegen)
    $used = @($Run.UsedActors)
    $pick = {
        Get-MRFActors | Where-Object { $_.IsHigh -and $_.Has3D -and $_.HasFace -and $_.Id -notin $used -and $_.Name } |
            Where-Object { -not $NeedsFacegen -or (Get-MRFProbe "headparts $($_.Id)") -match "facegen meshes" } |
            Select-Object -First 1
    }
    $actor = & $pick
    # The run used up the actors nearby: a copy of one placed at the player (facegen cases need a record's own face,
    # which a copy of a unique actor has).
    if (-not $actor -and $Purpose) {
        $model = Get-MRFActors | Where-Object { $_.IsHigh -and $_.Has3D -and $_.HasFace -and $_.Name -and $_.Id -notmatch "^FF" } | Select-Object -First 1
        if ($model) {
            Invoke-MRF -Command "console player.placeatme $($model.Npc)" | Out-Null
            Start-Sleep -Seconds 3
            $actor = & $pick
        }
    }
    if ($actor -and $Purpose) { $Run.UsedActors = $used + $actor.Id }
    return $actor
}

function Get-MRFSubject {
    <#
    .SYNOPSIS
        The nearest reference of a form type (or with a model path holding the filter). With -Place, when there is
        none, one placed at the player from the first form of -PlaceType whose model holds -PlaceFilter.
    #>
    param([string]$Filter, [string]$Exclude = "marker|fx|water|\.bto$", [switch]$Place, [string]$PlaceType = $Filter, [string]$PlaceFilter = "")
    $subject = Find-MRFReference -Filter $Filter -Exclude $Exclude | Select-Object -First 1
    if ($subject -or -not $Place) { return $subject }
    $form = Get-MRFForms -Type $PlaceType -Filter $PlaceFilter | Where-Object { $_.Path -match "\.nif$" -and $_.Path -notmatch $Exclude } |
        Select-Object -First 1
    if (-not $form) { return $null }
    Invoke-MRF -Command "console player.placeatme $($form.Id)" | Out-Null
    Start-Sleep -Seconds 2
    return Find-MRFReference -Filter $form.Path.Substring(7) -Radius 1500 -First 20 | Where-Object { $_.Base -eq $form.Id } | Select-Object -First 1
}

function Test-MRFReference {
    <# Swaps the model of the nearest reference of a type (or model filter) and checks the reference shows it. #>
    param([string]$Filter, [string]$Exclude = "marker|fx|water|\.bto$", [string[]]$Reload = @(), [double]$TimeoutSeconds = 6, [switch]$Place)
    $subject = Get-MRFSubject -Filter $Filter -Exclude $Exclude -Place:$Place
    if (-not $subject) { return New-MRFResult skip "no $Filter with a model nearby" }
    $result = Test-MRFSwap -Path $subject.Path -Probe "find $($subject.Id)|icemesh" -TimeoutSeconds $TimeoutSeconds `
        -Reload @($Reload | ForEach-Object { $_.Replace("{id}", $subject.Id).Replace("{base}", $subject.Base).Replace("{path}", $subject.Path) })
    $result.Detail = "$($subject.Id) $($subject.Path): $($result.Detail)"
    return $result
}

function Get-MRFPapyrusResult {
    <# Calls a function of the framework's script through the VM and waits for what it returned ($null on a timeout). #>
    param([Parameter(Mandatory)][string]$Function, [string]$Argument = "")
    Invoke-MRF -Command "papyrus $Function|$Argument" | Out-Null
    return Wait-MRFProbe -Probe "papyrus $Function" -Until { param($text) $text -notmatch "pending" }
}

function Test-MRFPapyrus {
    <#
    .SYNOPSIS
        Test-MRFReference through the framework's script: the reload is "papyrus <function>|<argument>", and the case
        passes when the reference shows the swap and the function returned true.
    #>
    param([Parameter(Mandatory)][string]$Function, [Parameter(Mandatory)][string]$Argument, [string]$Filter, [switch]$Place)
    if ((Get-MRFProbe "papyrus") -match "no script") { return New-MRFResult fail "MeshReloadFramework.pex did not load" }
    $result = Test-MRFReference -Filter $Filter -Place:$Place -Reload @("papyrus $Function|$Argument")
    if ($result.Status -ne "pass") { return $result }
    $returned = Wait-MRFProbe -Probe "papyrus $Function" -Until { param($text) $text -notmatch "pending" }
    if ($returned -notmatch "^$Function true$") { return New-MRFResult fail "MeshReloadFramework.$Function returned: $returned" }
    $result.Detail += ", returned true"
    return $result
}

function Test-MRFLine {
    <# Whether a probe's output has the line, trimmed. #>
    param([string]$Text, [Parameter(Mandatory)][string]$Line)
    return @($Text -split "`n" | ForEach-Object { $_.Trim() }) -contains $Line
}

function Test-MRFDone {
    <#
    .SYNOPSIS
        Swaps a path and reloads it, and passes when the done callback reports -Expect with the probe showing the swap
        at that moment (done is not reported early), the mod event -Event was sent, and the same holds for the restore.
    .PARAMETER Shows
        Takes the probe's output and the output before the swap; true while it shows the replacement.
    #>
    param(
        [Parameter(Mandatory)][string]$Path,
        [Parameter(Mandatory)][string]$Probe,
        [Parameter(Mandatory)][string[]]$Reload,
        [Parameter(Mandatory)][string]$Expect,
        [string]$Event = "",
        [string]$Source = (Get-MRFReplacement),
        [scriptblock]$Shows = { param($text, $before) $text -match "IceMesh" -or $text -match "(3rd|1st) [1-9]" },
        [double]$TimeoutSeconds = 10
    )
    $before = Get-MRFProbe $Probe
    if (& $Shows $before $before) { return New-MRFResult fail "the probe shows the replacement before the swap: $before" }
    $steps = @()
    foreach ($step in "swap", "restore") {
        Invoke-MRF -Command "donereset" | Out-Null
        if ($step -eq "swap") { Invoke-MRFServe -Path $Path -Source $Source -Reload $Reload | Out-Null }
        else { Invoke-MRFRestore -Path $Path -Reload $Reload | Out-Null }
        $done = Wait-MRFProbe -Probe "done" -Until { param($text) Test-MRFLine $text $Expect } -TimeoutSeconds $TimeoutSeconds
        $steps += [pscustomobject]@{ Step = $step; Done = $done; Shown = (& $Shows (Get-MRFProbe $Probe) $before); Events = (Get-MRFProbe "modevents") }
    }
    foreach ($step in $steps) {
        if (-not $step.Done) { return New-MRFResult fail "the $($step.Step) was not reported done: $(Get-MRFProbe 'done')" }
        if ($step.Shown -ne ($step.Step -eq "swap")) { return New-MRFResult fail "the $($step.Step) was reported done before it showed" }
        if ($Event -and -not (Test-MRFLine $step.Events $Event)) { return New-MRFResult fail "no mod event $Event for the $($step.Step): $($step.Events)" }
    }
    return New-MRFResult pass "$Expect reported done with the swap and the restore shown$(if ($Event) { ", $Event sent" })"
}

function Test-MRFWatch {
    <#
    .SYNOPSIS
        Points a nearby static's base at the loose file the test mod had at startup (meshes\mrftest\watch.nif: the game
        loads only loose files it had then), watches it with -Watch, and passes when changing the file reloads the
        static, the done callback reports it, and after -Unwatch a change no longer reloads. -Scope says what else a
        change reloads, checked on another reference of the base when one is near: everything that shows the mesh
        ("mesh", "base") or only the static ("reference"). Without the file (the first run) it keeps a mesh for the next
        start and skips. The watch, the file's bytes and the base's model end as they were. -Watch and -Unwatch are
        command lines, sent one at a time, with {path} (the watched file's), {id} (the static's) and {base}; -Check takes
        a step ("watch", "unwatch"), the commands' output and the framework log's line count before them, and says what
        failed.
    #>
    param(
        [Parameter(Mandatory)][string[]]$Watch,
        [Parameter(Mandatory)][string[]]$Unwatch,
        [ValidateSet("mesh", "reference", "base")][string]$Scope = "mesh",
        [scriptblock]$Check = { param($step, $text, $logStart) $null }
    )
    # A path an earlier case served stays in the resource registry, which outranks the file the base loads. A base with
    # a second reference near shows what else a change reloads.
    $candidates = @(Find-MRFReference -Filter "STAT" -Exclude "marker|fx|water|\.bto$" -First 40 | Where-Object {
            (Get-MRFProbe "served $($_.Path)") -match " no$"
        })
    $subject = $candidates | Group-Object Base | Where-Object Count -ge 2 | ForEach-Object { $_.Group[0] } | Select-Object -First 1
    if (-not $subject) { $subject = $candidates | Select-Object -First 1 }
    if (-not $subject) { return New-MRFResult skip "no static nearby whose mesh was not served" }
    $other = $candidates | Where-Object { $_.Base -eq $subject.Base -and $_.Id -ne $subject.Id } | Select-Object -First 1
    $folder = (Get-MRFConfig).CommandFolder
    $path = "meshes\mrftest\watch.nif"
    if ((Get-MRFProbe "loose $path") -notmatch "exists$") {
        Invoke-MRF -Command "dump $($subject.Path)|$(Join-Path $folder 'watch-startup.nif')" | Out-Null
        return New-MRFResult skip "the loose file it watches goes in the test mod before the game starts: run again"
    }
    $oldModel = $subject.Path.Substring(7)
    $probe = "find $($subject.Id)|icemesh"
    $shows = { param($text) $text -match "(3rd|1st) [1-9]" }
    $run = {
        param([string[]]$lines)
        $text = foreach ($line in $lines) {
            Invoke-MRF -Command $line.Replace("{path}", $path).Replace("{id}", $subject.Id).Replace("{base}", $subject.Base)
            Start-Sleep -Milliseconds 300
        }
        $text -join "`n"
    }
    $original = Join-Path $folder "watch-original.nif"
    $replacement = Join-Path $folder "watch-replacement.nif"
    Invoke-MRF -Command @("dump $path|$original", "dump $(Get-MRFReplacement)|$replacement") | Out-Null
    try {
        Invoke-MRF -Command @("setmodel $($subject.Base)|mrftest\watch.nif", "base $($subject.Base)") | Out-Null
        Start-Sleep -Seconds 1
        $loaded = Get-MRFProbe "ref $($subject.Id)"
        if ($loaded -match " 3D null") { return New-MRFResult fail "$($subject.Id) did not load ${path}: $loaded" }
        if (& $shows (Get-MRFProbe $probe)) { return New-MRFResult fail "$path shows the replacement before the change" }
        $logStart = Get-MRFLogCount
        $failure = & $Check "watch" (& $run $Watch) $logStart
        if ($failure) { return New-MRFResult fail $failure }

        Invoke-MRF -Command @("donereset", "writeloose $path|$replacement") | Out-Null
        if (-not (Wait-MRFProbe -Probe $probe -Until $shows -TimeoutSeconds 8)) { return New-MRFResult fail "the watched file changed, but $($subject.Id) did not reload" }
        $reported = if ($Scope -eq "mesh") { "path $path" } elseif ($Scope -eq "reference") { "reference $($subject.Id)" } else { "base $($subject.Base)" }
        if (-not (Wait-MRFProbe -Probe "done" -Until { param($text) Test-MRFLine $text $reported } -TimeoutSeconds 4)) { return New-MRFResult fail "the watcher's reload was not reported done as $reported" }
        $scopeDetail = "no other reference of the base near"
        if ($other) {
            $otherShows = & $shows (Get-MRFProbe "find $($other.Id)|icemesh")
            if ($Scope -eq "reference" -and $otherShows) { return New-MRFResult fail "$($other.Id), another reference of the base, reloaded too" }
            if ($Scope -ne "reference" -and -not $otherShows) { return New-MRFResult fail "$($other.Id), another reference of the base, did not reload" }
            $scopeDetail = if ($Scope -eq "reference") { "$($other.Id) of the same base kept its model" } else { "$($other.Id) of the same base reloaded too" }
        }
        Invoke-MRF -Command "writeloose $path|$original" | Out-Null
        if (-not (Wait-MRFProbe -Probe $probe -Until { param($text) -not (& $shows $text) } -TimeoutSeconds 8)) { return New-MRFResult fail "the file changed back, but $($subject.Id) did not reload" }

        $logStart = Get-MRFLogCount
        $failure = & $Check "unwatch" (& $run $Unwatch) $logStart
        if ($failure) { return New-MRFResult fail $failure }
        Invoke-MRF -Command "writeloose $path|$replacement" | Out-Null
        Start-Sleep -Seconds 3
        if (& $shows (Get-MRFProbe $probe)) { return New-MRFResult fail "$($subject.Id) reloaded after the watch ended" }
        return New-MRFResult pass "$($subject.Id) showing $path reloaded on each change while watched, not after; $scopeDetail"
    } finally {
        Invoke-MRF -Command @("unwatch $path", "unwatchref $($subject.Id)", "unwatchbase $($subject.Base)", "writeloose $path|$original", "setmodel $($subject.Base)|$oldModel", "base $($subject.Base)") | Out-Null
        Wait-MRFProbe -Probe $probe -Until { param($text) -not (& $shows $text) } | Out-Null
    }
}

function Test-MRFConsoleWatch {
    <# Test-MRFWatch through the console: the console printed that it watches, and that it no longer does. #>
    param([Parameter(Mandatory)][string[]]$Watch, [Parameter(Mandatory)][string[]]$Unwatch, [string]$Scope = "mesh", [string]$Stopped = "^mrf: no longer watching")
    Invoke-MRFConsole {
        Test-MRFWatch -Watch $Watch -Unwatch $Unwatch -Scope $Scope -Check {
            param($step, $text, $logStart)
            Start-Sleep -Milliseconds 300
            $printed = Get-MRFConsoleLines -After $logStart
            $expected = if ($step -eq "watch") { "^mrf: watching " } else { $Stopped }
            if (-not ($printed -match $expected)) { "the console did not print '$expected': $($printed -join '; ')" }
        }
    }
}

function Test-MRFPapyrusWatch {
    <# Test-MRFWatch through the framework's script: each MRF_ function called returned true. #>
    param([Parameter(Mandatory)][string]$Watch, [Parameter(Mandatory)][string]$Unwatch, [string]$Scope = "mesh")
    Test-MRFWatch -Watch "papyrus $Watch" -Unwatch "papyrus $Unwatch" -Scope $Scope -Check {
        param($step, $text)
        foreach ($function in @([regex]::Matches($text, "MeshReloadFramework\.(MRF_\w+)\(") | ForEach-Object { $_.Groups[1].Value } | Select-Object -Unique)) {
            $returned = Wait-MRFProbe -Probe "papyrus $function" -Until { param($t) $t -notmatch "pending" }
            if ($returned -notmatch "^$function true$") { return "$function returned: $returned" }
        }
    }
}

function Get-MRFConsoleLines {
    <# What the mrf console command printed since the log line count -After, from the framework's log. #>
    param([int]$After)
    return @(Get-MRFLogLines -After $After | Where-Object { $_ -match "Console: mrf: " } | ForEach-Object { $_ -replace '^.*Console: ', '' })
}

function Invoke-MRFConsole {
    <# Opens the console, runs the block, and closes the console again. #>
    param([Parameter(Mandatory)][scriptblock]$Body)
    Invoke-MRF -Command "menu open|Console" | Out-Null
    Start-Sleep -Milliseconds 800
    try { return & $Body } finally { Invoke-MRF -Command "menu close|Console" | Out-Null }
}

function Get-MRFSpareFormPath {
    <# Another model of a form type than the given one, by a filter on its path or name. #>
    param([string]$Type, [string]$Filter, [string]$Not)
    foreach ($form in Get-MRFForms -Type $Type -Filter $Filter) {
        if ($form.Path -ne $Not -and $form.Path -match "\.nif$") { return $form.Path }
    }
    return $null
}

function Get-MRFForms {
    <# Forms of a type whose model path or name holds the filter: Id, Name, Path (a meshes\ path, or empty). #>
    param([string]$Type, [string]$Filter = "")
    return @(Get-MRFProbeLines "forms $Type|$Filter" | ForEach-Object {
            if ($_ -match "^\s+([0-9A-F]{8}) \[(.*?)\] (.*)$") {
                [pscustomobject]@{ Id = $Matches[1]; Name = $Matches[2]; Path = if ($Matches[3]) { ConvertTo-MRFMeshPath $Matches[3] } else { "" } }
            }
        })
}

function Get-MRFDestructibles {
    <# Destructible references with 3D near the player: Id, Base, Distance, Stages (meshes\ paths). #>
    param([int]$Radius = 600)
    $found = @()
    foreach ($line in Get-MRFProbeLines "destructibles $Radius") {
        if ($line -match "^\s+([0-9A-F]{8}) base ([0-9A-F]{8}) \S+ d=(\d+) ") {
            $found += [pscustomobject]@{ Id = $Matches[1]; Base = $Matches[2]; Distance = [int]$Matches[3]; Stages = @() }
        } elseif ($line -match "^\s+stage \d+ (.+)$" -and $found.Count) {
            $found[-1].Stages += ConvertTo-MRFMeshPath $Matches[1]
        }
    }
    return @($found | Sort-Object Distance)
}

function Get-MRFLodBlocks {
    <# Level 4 LOD blocks of Tamriel that are loaded around the player, with their .bto and .btr paths. #>
    $cell = Get-MRFPlayerCell
    $baseX = [math]::Floor($cell.X / 4) * 4
    $baseY = [math]::Floor($cell.Y / 4) * 4
    # Nearest first: farther blocks stream in and out while the player moves.
    foreach ($dx in 8, -8, 0, 12, -12) {
        foreach ($dy in 0, 8, -8, 12, -12) {
            if ($dx -eq 0 -and $dy -eq 0) { continue }
            $x = $baseX + $dx; $y = $baseY + $dy
            $probe = "lod 4|$x|$y"
            $text = Get-MRFProbe $probe
            if ($text -notmatch "node ") { continue }
            [pscustomobject]@{
                Probe = $probe
                HasObjects = $text -match "objects 0x[0-9a-f]{4,} block 0x[0-9a-f]{4,}"
                HasTerrain = $text -match "terrain 0x[0-9a-f]{4,}"
                HasTrees = $text -match "trees 0x[0-9a-f]{4,} block 0x[0-9a-f]{4,}"
                Objects = "meshes\terrain\tamriel\objects\tamriel.4.$x.$y.bto"
                Terrain = "meshes\terrain\tamriel\tamriel.4.$x.$y.btr"
                Trees = "meshes\terrain\tamriel\trees\tamriel.4.$x.$y.btt"
            }
        }
    }
}

function Test-MRFWater {
    <#
    .SYNOPSIS
        After a water reload: the water collision manager must not update a placeable water whose phantom went with
        the old 3D (it crashes once something is in the water), and every water reference must have one again.
    #>
    param([Parameter(Mandatory)]$Result)
    Start-Sleep -Seconds 1
    $updates = Get-MRFProbe "waterupdates"
    if ($updates -match "stale [1-9]") {
        return New-MRFResult fail "$($Result.Detail); the water collision manager kept stale updates: $(($updates -split "`n")[0])"
    }
    if ($updates -match "water updates 0 " -and (Get-MRFProbe "water") -match "water ref") {
        return New-MRFResult fail "$($Result.Detail); no water reference has collision after the reload"
    }
    $Result.Detail += "; $(($updates -split "`n")[0])"
    return $Result
}

function Get-MRFArmorSource {
    <#
    .SYNOPSIS
        For a skinned armor part, another armor addon's model of the same kind (torso, boots, helmet...) from another
        folder, as a map from each file of the part (both of a weighted pair) to the matching file of the other model.
        A skinned part cannot take the default replacement: the engine skins what it attaches as a body part.
    #>
    param([Parameter(Mandatory)][string]$Part)
    $kinds = "cuirass", "torso", "body", "boots", "feet", "gauntlets", "gloves", "hands", "helmet", "hood", "hat", "head", "shield"
    $file = Split-Path $Part -Leaf
    $kind = $kinds | Where-Object { $file -match $_ } | Select-Object -First 1
    if (-not $kind) { return $null }
    $folder = Split-Path $Part -Parent
    $isWeighted = $Part -match "_[01]\.nif$"
    $other = Get-MRFForms -Type "ARMA" -Filter $kind | Where-Object {
        $_.Path -and (Split-Path $_.Path -Parent) -ne $folder -and (($_.Path -match "_[01]\.nif$") -eq $isWeighted) -and $_.Path -notmatch "1stperson"
    } | Select-Object -First 1
    if (-not $other) { return $null }
    $map = @{}
    $sources = @(Get-MRFWeightPaths $other.Path)
    $paths = @(Get-MRFWeightPaths $Part)
    for ($i = 0; $i -lt $paths.Count; $i++) { $map[$paths[$i]] = $sources[[math]::Min($i, $sources.Count - 1)] }
    return $map
}

function Select-MRFFighter {
    <# A nearby actor that fights rather than flees (a guard or soldier) and has a weapon, other than the used ones. #>
    param([hashtable]$Run, [string]$Purpose)
    $used = @($Run.UsedActors)
    $actor = Get-MRFActors | Where-Object { $_.IsHigh -and $_.Has3D -and $_.Id -notin $used -and $_.Name -match "Guard|Soldier|Warrior|Legionnaire" } |
        Select-Object -First 1
    if ($actor -and $Purpose) { $Run.UsedActors = $used + $actor.Id }
    return $actor
}

function Enter-MRFCombat {
    <# Puts an actor in combat with the player (god mode is on), so it draws; returns whether it drew. #>
    param([Parameter(Mandatory)][string]$Id)
    Invoke-MRF -Command "console $Id.startcombat player" | Out-Null
    return [bool](Wait-MRFProbe -Probe "casting $Id" -Until { param($text) $text -match "drawn True" } -TimeoutSeconds 8)
}

function Exit-MRFCombat {
    param([Parameter(Mandatory)][string]$Id)
    Invoke-MRF -Command @("console $Id.stopcombat", "console player.stopcombat", "console $Id.stopcombatalarm") | Out-Null
    Start-Sleep -Seconds 1
}

function New-MRFWeb {
    <# Places the spider web in front of the player and returns it with its stage model. #>
    Invoke-MRF -Command "console player.placeatme $($MRFForms.SpiderWeb)" | Out-Null
    Start-Sleep -Seconds 2
    return Get-MRFDestructibles | Where-Object { $_.Base -eq $MRFForms.SpiderWeb -and $_.Stages.Count } | Select-Object -First 1
}

function Edit-MRFTexturePath {
    <#
    .SYNOPSIS
        Writes a copy of a mesh with the first texture path changed by one letter (same length, so the file stays
        valid), and returns the copy and the changed path text. The facegen cases look for that text on the head.
    #>
    param([Parameter(Mandatory)][string]$Path, [Parameter(Mandatory)][string]$Folder)
    $dump = Join-Path $Folder "edit-source.nif"
    Invoke-MRF -Command "dump $Path|$dump" | Out-Null
    $bytes = [IO.File]::ReadAllBytes($dump)
    $text = [Text.Encoding]::ASCII.GetString($bytes)
    $at = $text.IndexOf("textures\", [StringComparison]::OrdinalIgnoreCase)
    if ($at -lt 0) { return $null }
    $letter = $at + 9
    $bytes[$letter] = if ($bytes[$letter] -eq [byte][char]"Q") { [byte][char]"Z" } else { [byte][char]"Q" }
    $edited = Join-Path $Folder "edit-result.nif"
    [IO.File]::WriteAllBytes($edited, $bytes)
    $end = $text.IndexOf(".dds", $at, [StringComparison]::OrdinalIgnoreCase)
    $marker = [Text.Encoding]::ASCII.GetString($bytes, $at, [Math]::Max($end - $at, 12))
    return [pscustomobject]@{ File = $edited; Marker = $marker }
}

function Invoke-MRFHands {
    <# Readies or lowers the player's hands with the R key; returns $false when the game is not in the foreground. #>
    param([bool]$IsDrawn)
    $isDone = { ((Get-MRFProbe "casting 00000014") -match "drawn True") -eq $IsDrawn }
    if (& $isDone) { return $true }
    # The game's input queue first, then real input as a fallback.
    Send-MRFButton -UserEvent "Ready Weapon" -Id $MRFDirectInput.R
    Start-Sleep -Seconds 2
    if (& $isDone) { return $true }
    if (-not (Show-MRFGame)) { return $false }
    Send-MRFKey -Scan $MRFDirectInput.R
    Start-Sleep -Seconds 2
    return (& $isDone)
}

function Get-MRFEquippedPart {
    <# Equips an item on the player and returns the part path its biped shows (matched by a filter). #>
    param([string]$Item, [string]$Filter)
    Invoke-MRF -Command @("console player.additem $Item 1", "console player.equipitem $Item") | Out-Null
    Start-Sleep -Seconds 2
    return Get-MRFPartPaths "ref 00000014" | Where-Object { $_ -match $Filter } | Select-Object -First 1
}

# ------------------------------------------------------------------------------------------------------------ cases

$MRFCases = @(
    # Held models nobody accounts for, right after the load (loading screen, main menu leftovers).
    @{ Name = "audit-start"; Row = "(audit)"; Scene = "Town"; Test = { New-MRFResult info ((Get-MRFProbeLines "audit") -join "`n") } }

    # ---- Objects and the world
    @{ Name = "static"; Row = "Placed objects"; Scene = "Town"; Test = {
            param($run)
            $material = @(Get-MRFProbeLines "material 8192" | ForEach-Object { if ($_ -match "^\s+([0-9A-F]{8}) ") { $Matches[1] } })
            $subject = Find-MRFReference -Filter "STAT" -Exclude "marker|fx|water" -First 20 | Where-Object { $_.Id -notin $material } |
                Select-Object -First 1
            if (-not $subject) { return New-MRFResult skip "no static without a directional material nearby" }
            $result = Test-MRFSwap -Path $subject.Path -Probe "find $($subject.Id)|icemesh"
            $result.Detail = "$($subject.Id) $($subject.Path): $($result.Detail)"
            $result
        }
    }
    @{ Name = "scaled-static"; Row = "Scaled objects"; Scene = "Town"; Test = {
            # Clone3D keeps a scaled reference's copy in the model database as <model>.<scale> (1.7.99 0x1402760A0).
            $material = @(Get-MRFProbeLines "material 8192" | ForEach-Object { if ($_ -match "^\s+([0-9A-F]{8}) ") { $Matches[1] } })
            $subject = Find-MRFReference -Filter "STAT" -Exclude "marker|fx|water" -First 400 |
                Where-Object { [math]::Abs($_.Scale - 1) -gt 0.01 -and $_.Id -notin $material } | Select-Object -First 1
            if (-not $subject) { return New-MRFResult skip "no scaled static nearby" }
            $result = Test-MRFSwap -Path $subject.Path -Probe "find $($subject.Id)|icemesh"
            $result.Detail = "$($subject.Id) scale $($subject.Scale) $($subject.Path): $($result.Detail)"
            $result
        }
    }
    @{ Name = "clutter"; Row = "Placed objects"; Scene = "Town"; Test = { Test-MRFReference -Filter "MISC" -Place } }
    @{ Name = "havok-object"; Row = "Placed objects"; Scene = "Town"; Test = {
            # Clutter that physics moved stays where it came to rest, at the same angle, when its 3D is reloaded.
            $readPlace = {
                param($id)
                $text = Get-MRFProbe "place $id"
                $number = "(-?[\d.]+)"
                if ($text -notmatch "^place (\S+) reference $number $number $number angle \S+ \S+ \S+ root $number $number $number up $number $number $number") { return $null }
                [pscustomobject]@{
                    Root = $Matches[1]; Reference = @([double]$Matches[2], [double]$Matches[3], [double]$Matches[4])
                    At = @([double]$Matches[5], [double]$Matches[6], [double]$Matches[7]); Up = @([double]$Matches[8], [double]$Matches[9], [double]$Matches[10])
                    Motion = if ($text -match "motion (\d+)") { [int]$Matches[1] } else { -1 }; Text = $text
                }
            }
            $distance = { param($a, $b) [math]::Sqrt(($a[0] - $b[0]) * ($a[0] - $b[0]) + ($a[1] - $b[1]) * ($a[1] - $b[1]) + ($a[2] - $b[2]) * ($a[2] - $b[2])) }
            # At rest: two samples half a second apart within half a unit.
            $atRest = {
                param($id)
                $last = $null
                foreach ($try in 1..24) {
                    $now = & $readPlace $id
                    if (-not $now) { return $null }
                    if ($last -and (& $distance $now.At $last.At) -lt 0.5 -and (& $distance $now.Up $last.Up) -lt 0.002) { return $now }
                    $last = $now
                    Start-Sleep -Milliseconds 500
                }
                return $null
            }
            # Clutter with a body: the cell's own, or a plate placed at the player when none of those moves. The cell keeps
            # its clutter fixed (motion 5) until something touches it; the push frees it first, as a knock does. Some
            # bodies do not move (a crate's), and the next is tried.
            $tryPush = {
                param($candidate)
                $start = & $readPlace $candidate.Id
                if (-not $start -or $start.Motion -lt 1 -or $start.Motion -gt 5) { return $null }
                Invoke-MRF -Command "push $($candidate.Id)|90|60|220" | Out-Null
                Start-Sleep -Seconds 1
                $rest = & $atRest $candidate.Id
                $pushed = if ($rest) { & $distance $rest.At $start.At } else { 0 }
                $script:tried += "$($candidate.Path) $([math]::Round($pushed, 1))"
                if ($rest -and $pushed -ge 5) { return [pscustomobject]@{ Subject = $candidate; Start = $start; Rest = $rest; Pushed = $pushed } }
                return $null
            }
            $script:tried = @()
            $candidates = @(foreach ($type in "MISC", "INGR", "ALCH") {
                    Find-MRFReference -Filter $type -Exclude "marker|fx|water" -Radius 8000 -First 30 | Where-Object { $_.Id -notmatch "^FF" }
                }) | Sort-Object Distance | Select-Object -First 8
            $moved = $null
            foreach ($candidate in $candidates) {
                $moved = & $tryPush $candidate
                if ($moved) { break }
            }
            if (-not $moved) {
                $form = @(Get-MRFForms -Type "MISC" -Filter "plate") + @(Get-MRFForms -Type "MISC" -Filter "clutter\common\") |
                    Where-Object { $_.Path -match "\.nif$" } | Select-Object -First 1
                if ($form) {
                    Invoke-MRF -Command "console player.placeatme $($form.Id)" | Out-Null
                    Start-Sleep -Seconds 2
                    $placed = Find-MRFReference -Filter $form.Path.Substring(7) -Radius 1500 -First 20 | Where-Object { $_.Base -eq $form.Id } | Select-Object -First 1
                    # Away from the player, whose body holds down what is placed at its feet.
                    $player = & $readPlace "00000014"
                    if ($placed -and $player) {
                        Invoke-MRF -Command @("console $($placed.Id).setpos x $($player.At[0] + 120)", "console $($placed.Id).setpos z $($player.At[2] + 40)") | Out-Null
                        Start-Sleep -Seconds 1
                        [void](& $atRest $placed.Id)
                    }
                    if ($placed) { $moved = & $tryPush $placed }
                }
            }
            $subject = if ($moved) { $moved.Subject }
            $start = if ($moved) { $moved.Start }
            $rest = if ($moved) { $moved.Rest }
            $pushed = if ($moved) { $moved.Pushed }
            if (-not $subject) { return New-MRFResult skip "no clutter moved and came to rest: $($script:tried -join ', ')" }
            $notes = @("$($subject.Id) motion $($start.Motion) pushed $([math]::Round($pushed, 1)) units; its reference is $([math]::Round((& $distance $rest.Reference $rest.At), 1)) from its 3D")
            foreach ($reload in @("ref $($subject.Id)", "mesh $($subject.Path)")) {
                $before = & $atRest $subject.Id
                Invoke-MRF -Command $reload | Out-Null
                $rebuilt = Wait-MRFProbe -Probe "place $($subject.Id)" -Until { param($text) $text -match "^place (\S+)" -and $Matches[1] -ne $before.Root } -TimeoutSeconds 4
                if (-not $rebuilt) { return New-MRFResult fail "$reload did not rebuild $($subject.Path)'s 3D" }
                $first = & $readPlace $subject.Id
                Start-Sleep -Seconds 1
                $after = & $atRest $subject.Id
                if (-not $after) { return New-MRFResult fail "$($subject.Path) did not come to rest after $reload`: $($first.Text)" }
                $jump = & $distance $first.At $before.At
                $shift = & $distance $after.At $before.At
                $tilt = & $distance $after.Up $before.Up
                $notes += "$($reload.Split(' ')[0]): shown $([math]::Round($jump, 1)) from where it lay, at rest $([math]::Round($shift, 1)) away, up axis off by $([math]::Round($tilt, 3)), motion $($after.Motion)"
                if ($shift -gt 2 -or $tilt -gt 0.05) {
                    return New-MRFResult fail "$($subject.Path) moved on reload: $($notes -join '; '). Before: $($before.Text). After: $($after.Text)"
                }
            }
            New-MRFResult pass "$($subject.Path) stayed where physics left it: $($notes -join '; ')"
        }
    }
    @{ Name = "furniture"; Row = "Placed objects"; Scene = "Town"; Test = { Test-MRFReference -Filter "FURN" } }
    @{ Name = "door"; Row = "Placed objects"; Scene = "Town"; Test = { Test-MRFReference -Filter "DOOR" } }
    @{ Name = "activator"; Row = "Placed objects"; Scene = "Town"; Test = { Test-MRFReference -Filter "ACTI" } }
    @{ Name = "light-object"; Row = "Lights and movable statics with a model"; Scene = "Town"; Test = { Test-MRFReference -Filter "LIGH" -Place } }
    @{ Name = "movable-static"; Row = "Lights and movable statics with a model"; Scene = "Town"; Test = { Test-MRFReference -Filter "MSTT" } }
    @{ Name = "container"; Row = "Animated containers and objects"; Scene = "Town"; Test = {
            Test-MRFReference -Filter "CONT" -TimeoutSeconds 10
        }
    }
    @{ Name = "export-mesh"; Row = "MRF_ReloadMesh"; Scene = "Town"; Test = {
            Test-MRFReference -Filter "STAT" -Reload @("mesh {path}")
        }
    }
    @{ Name = "export-reference"; Row = "MRF_ReloadReference"; Scene = "Town"; Test = {
            Test-MRFReference -Filter "MISC" -Place -Reload @("ref {id}")
        }
    }
    @{ Name = "export-base"; Row = "MRF_ReloadBase"; Scene = "Town"; Test = {
            Test-MRFReference -Filter "FURN" -Reload @("base {base}")
        }
    }
    @{ Name = "export-loaded-models"; Row = "MRF_ForEachLoadedModel"; Scene = "Town"; Test = {
            $subject = Find-MRFReference -Filter "STAT" -Exclude "marker"
            if (-not $subject) { return New-MRFResult skip "no static nearby" }
            $text = Get-MRFProbe "loaded $($subject.Path.Substring(7))"
            if ($text -match "total (\d+)" -and [int]$Matches[1] -gt 0 -and $text.Contains($subject.Path.Substring(7))) {
                return New-MRFResult pass "$($Matches[0]), lists $($subject.Path)"
            }
            New-MRFResult fail "does not list $($subject.Path): $text"
        }
    }
    @{ Name = "papyrus-mesh"; Row = "MeshReloadFramework.MRF_ReloadMesh"; Scene = "Town"; Test = {
            Test-MRFPapyrus -Function "MRF_ReloadMesh" -Argument "{path}" -Filter "STAT"
        }
    }
    @{ Name = "papyrus-reference"; Row = "MeshReloadFramework.MRF_ReloadReference"; Scene = "Town"; Test = {
            Test-MRFPapyrus -Function "MRF_ReloadReference" -Argument "{id}" -Filter "MISC" -Place
        }
    }
    @{ Name = "papyrus-base"; Row = "MeshReloadFramework.MRF_ReloadBase"; Scene = "Town"; Test = {
            Test-MRFPapyrus -Function "MRF_ReloadBase" -Argument "{base}" -Filter "FURN"
        }
    }
    @{ Name = "papyrus-nothing-queued"; Row = "MeshReloadFramework.MRF_ReloadMesh"; Scene = "Town"; Test = {
            # None and an empty path queue nothing, and say so.
            $failed = @()
            foreach ($call in @(@("MRF_ReloadMesh", ""), @("MRF_ReloadReference", "0"), @("MRF_ReloadBase", "0"))) {
                $returned = Get-MRFPapyrusResult -Function $call[0] -Argument $call[1]
                if ($returned -notmatch "^$($call[0]) false$") { $failed += "$($call[0]): $returned" }
            }
            if ($failed.Count) { return New-MRFResult fail ($failed -join "; ") }
            New-MRFResult pass "MRF_ReloadMesh(`"`"), MRF_ReloadReference(None) and MRF_ReloadBase(None) returned false"
        }
    }
    @{ Name = "papyrus-loaded-models"; Row = "MeshReloadFramework.MRF_GetLoadedModels"; Scene = "Town"; Test = {
            $subject = Find-MRFReference -Filter "STAT" -Exclude "marker"
            if (-not $subject) { return New-MRFResult skip "no static nearby" }
            # Spelled otherwise than the reported paths, which the filter has to match anyway.
            $filter = $subject.Path.Substring(7).ToUpperInvariant().Replace("\", "/")
            $models = Get-MRFPapyrusResult -Function "MRF_GetLoadedModels" -Argument $filter
            $lines = @($models -split "`n" | Select-Object -Skip 1 | ForEach-Object { $_.Trim() } | Where-Object { $_ -notmatch "^total " })
            if ($lines -notcontains $subject.Path) { return New-MRFResult fail "MRF_GetLoadedModels($filter) does not list $($subject.Path): $models" }
            if (@($lines | Select-Object -Unique).Count -ne $lines.Count) { return New-MRFResult fail "MRF_GetLoadedModels lists a path twice: $models" }
            $all = Get-MRFPapyrusResult -Function "MRF_GetLoadedModels"
            if ($all -notmatch "total (\d+)" -or [int]$Matches[1] -lt $lines.Count) { return New-MRFResult fail "MRF_GetLoadedModels() lists fewer: $all" }
            New-MRFResult pass "lists $($subject.Path) for $filter, $($Matches[0]) in all"
        }
    }
    @{ Name = "papyrus-loaded-forms"; Row = "MeshReloadFramework.MRF_GetLoadedModelForms"; Scene = "Town"; Test = {
            $subject = Find-MRFReference -Filter "STAT" -Exclude "marker"
            if (-not $subject) { return New-MRFResult skip "no static nearby" }
            # Without the leading meshes\, as MRF_ReloadMesh takes it.
            $forms = Get-MRFPapyrusResult -Function "MRF_GetLoadedModelForms" -Argument $subject.Path.Substring(7)
            if ($forms -notmatch "(?m)^\s+$($subject.Base)$") { return New-MRFResult fail "MRF_GetLoadedModelForms($($subject.Path)) lacks $($subject.Base): $forms" }
            $none = Get-MRFPapyrusResult -Function "MRF_GetLoadedModelForms" -Argument "mrftest\nothing.nif"
            if ($none -notmatch "total 0") { return New-MRFResult fail "a path nothing shows returned forms: $none" }
            New-MRFResult pass "$($subject.Path) is owned by $($subject.Base)"
        }
    }
    @{ Name = "done-mesh"; Row = "MRF_RegisterReloadDoneCallback"; Covers = @("MRF_MeshReloaded"); Scene = "Town"; Test = {
            $subject = Get-MRFSubject -Filter "STAT"
            if (-not $subject) { return New-MRFResult skip "no static nearby" }
            Test-MRFDone -Path $subject.Path -Probe "find $($subject.Id)|icemesh" -Reload "mesh $($subject.Path)" `
                -Expect "path $($subject.Path)" -Event "MRF_MeshReloaded|$($subject.Path)|00000000"
        }
    }
    @{ Name = "done-reference"; Row = "MRF_ReferenceReloaded"; Scene = "Town"; Test = {
            $subject = Get-MRFSubject -Filter "MISC" -Place
            if (-not $subject) { return New-MRFResult skip "no clutter nearby" }
            Test-MRFDone -Path $subject.Path -Probe "find $($subject.Id)|icemesh" -Reload "ref $($subject.Id)" `
                -Expect "reference $($subject.Id)" -Event "MRF_ReferenceReloaded||$($subject.Id)"
        }
    }
    @{ Name = "done-base"; Row = "MRF_BaseReloaded"; Scene = "Town"; Test = {
            $subject = Get-MRFSubject -Filter "FURN"
            if (-not $subject) { return New-MRFResult skip "no furniture nearby" }
            Test-MRFDone -Path $subject.Path -Probe "find $($subject.Id)|icemesh" -Reload "base $($subject.Base)" `
                -Expect "base $($subject.Base)" -Event "MRF_BaseReloaded||$($subject.Base)"
        }
    }
    @{ Name = "done-head-part"; Row = "MRF_MeshReloaded"; Scene = "Town"; Test = {
            # A head part is requested again a few frames later, once the old head let go of it: done waits for that.
            $hair = Get-MRFProbeLines "headparts 00000014" | ForEach-Object { if ($_ -match "type 3 (\S.+\.nif)$") { ConvertTo-MRFMeshPath $Matches[1] } } | Select-Object -First 1
            if (-not $hair) { return New-MRFResult skip "the player has no hair part" }
            $source = Get-MRFSpareFormPath -Type "HDPT" -Filter "hair" -Not $hair
            Test-MRFDone -Path $hair -Probe "face 00000014" -Reload "mesh $hair" -Source $source -Expect "path $hair" `
                -Event "MRF_MeshReloaded|$hair|00000000" -Shows { param($text, $before) (ConvertTo-MRFContent $text) -ne (ConvertTo-MRFContent $before) }
        }
    }
    @{ Name = "done-unregister"; Row = "MRF_UnregisterReloadDoneCallback"; Covers = @("MRF_RegisterReloadDoneCallback"); Scene = "Town"; Test = {
            # Unregistered, the callback hears nothing; registered again, it does. A second call of either changes
            # nothing and says so.
            $subject = Get-MRFSubject -Filter "STAT"
            if (-not $subject) { return New-MRFResult skip "no static nearby" }
            $line = "path $($subject.Path)"
            $event = [regex]::Escape("MRF_MeshReloaded|$($subject.Path)|")
            try {
                $stopped = Invoke-MRF -Command @("donestop", "donestop")
                if ($stopped -notmatch "= true[\s\S]*= false") { return New-MRFResult fail "unregistering twice did not return true, then false: $stopped" }
                Invoke-MRF -Command @("donereset", "mesh $($subject.Path)") | Out-Null
                # The mod events come from the framework's own callback: they show the request was reported.
                if (-not (Wait-MRFProbe -Probe "modevents" -Until { param($text) $text -match $event })) { return New-MRFResult fail "the reload was not reported at all" }
                if (Test-MRFLine (Get-MRFProbe "done") $line) { return New-MRFResult fail "the unregistered callback was called" }
                $started = Invoke-MRF -Command @("donestart", "donestart")
                if ($started -notmatch "= true[\s\S]*= false") { return New-MRFResult fail "registering twice did not return true, then false: $started" }
                Invoke-MRF -Command @("donereset", "mesh $($subject.Path)") | Out-Null
                if (-not (Wait-MRFProbe -Probe "done" -Until { param($text) Test-MRFLine $text $line })) { return New-MRFResult fail "registered again, the callback was not called" }
                New-MRFResult pass "unregistered, the callback missed $($subject.Path); registered again, it got it"
            } finally {
                Invoke-MRF -Command "donestart" | Out-Null
            }
        }
    }
    @{ Name = "watch-mesh"; Row = "MRF_WatchMesh"; Covers = @("MRF_UnwatchMesh"); Scene = "Town"; Test = {
            Test-MRFWatch -Watch "watch {path}" -Unwatch "unwatch {path}" -Scope "mesh" -Check {
                param($step, $text)
                if ($text -notmatch "= true") { "$step returned: $text" }
            }
        }
    }
    @{ Name = "watch-reference"; Row = "MRF_WatchReference"; Covers = @("MRF_UnwatchReference"); Scene = "Town"; Test = {
            Test-MRFWatch -Watch "watchref {id}" -Unwatch "unwatchref {id}" -Scope "reference" -Check {
                param($step, $text)
                if ($text -notmatch "= true") { "$step returned: $text" }
            }
        }
    }
    @{ Name = "watch-base"; Row = "MRF_WatchBase"; Covers = @("MRF_UnwatchBase"); Scene = "Town"; Test = {
            Test-MRFWatch -Watch "watchbase {base}" -Unwatch "unwatchbase {base}" -Scope "base" -Check {
                param($step, $text)
                if ($text -notmatch "= true") { "$step returned: $text" }
            }
        }
    }
    @{ Name = "watch-archive"; Row = "MRF_WatchMesh"; Covers = @("MRF_UnwatchMesh", "MRF_WatchReference", "MRF_UnwatchReference"); Scene = "Town"; Test = {
            # A mesh only an archive has is not watched, nor one a loose file written since the game started covers: the
            # archive's file outranks it. Nor is a reference whose meshes are all in archives.
            $subject = Find-MRFReference -Filter "STAT" -Exclude "marker|fx|water|\.bto$" -First 40 | Where-Object {
                (Get-MRFProbe "served $($_.Path)") -match " no$" -and (Get-MRFProbe "loose $($_.Path)") -match " none$"
            } | Select-Object -First 1
            if (-not $subject) { return New-MRFResult skip "no static nearby whose mesh was not served and has no loose file" }
            $path = $subject.Path
            $copy = Join-Path (Get-MRFConfig).CommandFolder "watch-original.nif"
            try {
                $archiveOnly = Invoke-MRF -Command @("watch $path", "unwatch $path")
                $references = Invoke-MRF -Command @("watchref $($subject.Id)", "unwatchref $($subject.Id)")
                $covered = Invoke-MRF -Command @("dump $path|$copy", "writeloose $path|$copy", "watch $path", "unwatch $path")
            } finally {
                Invoke-MRF -Command "removeloose $path" | Out-Null
            }
            foreach ($text in $archiveOnly, $references, $covered) {
                if ($text -notmatch "MRF_Watch\w+\(.+\) = false" -or $text -notmatch "MRF_Unwatch\w+\(.+\) = false") { return New-MRFResult fail $text }
            }
            New-MRFResult pass "$path is in an archive: not watched, with or without a loose file written since, nor $($subject.Id)"
        }
    }
    @{ Name = "watch-papyrus-mesh"; Row = "MeshReloadFramework.MRF_WatchMesh"; Covers = @("MeshReloadFramework.MRF_UnwatchMesh"); Scene = "Town"; Test = {
            Test-MRFPapyrusWatch -Watch "MRF_WatchMesh|{path}" -Unwatch "MRF_UnwatchMesh|{path}" -Scope "mesh"
        }
    }
    @{ Name = "watch-papyrus-reference"; Row = "MeshReloadFramework.MRF_WatchReference"; Covers = @("MeshReloadFramework.MRF_UnwatchReference"); Scene = "Town"; Test = {
            Test-MRFPapyrusWatch -Watch "MRF_WatchReference|{id}" -Unwatch "MRF_UnwatchReference|{id}" -Scope "reference"
        }
    }
    @{ Name = "watch-papyrus-base"; Row = "MeshReloadFramework.MRF_WatchBase"; Covers = @("MeshReloadFramework.MRF_UnwatchBase"); Scene = "Town"; Test = {
            Test-MRFPapyrusWatch -Watch "MRF_WatchBase|{base}" -Unwatch "MRF_UnwatchBase|{base}" -Scope "base"
        }
    }
    @{ Name = "console-reload-mesh"; Row = "mrf reload <target>"; Scene = "Town"; Test = {
            Invoke-MRFConsole {
                $logStart = Get-MRFLogCount
                $result = Test-MRFReference -Filter "STAT" -Reload @("consoletype mrf reload {path}")
                $printed = Get-MRFConsoleLines -After $logStart
                if ($result.Status -eq "pass" -and -not ($printed -match "^mrf: reloaded meshes\\")) {
                    return New-MRFResult fail "the console did not print that it reloaded: $($printed -join '; ')"
                }
                if ($printed -match "^mrf: no file is at") { return New-MRFResult fail "it warned about a path a file is at: $($printed -join '; ')" }
                $result
            }
        }
    }
    @{ Name = "console-reload-missing"; Row = "mrf reload <target>"; Scene = "Town"; Test = {
            # A path no file is at: the console says so and reloads nothing.
            $path = "meshes\mrftest\nothing.nif"
            if ((Get-MRFProbe "loose $path") -match "exists$") { return New-MRFResult skip "a file is at $path" }
            Invoke-MRFConsole {
                $logStart = Get-MRFLogCount
                Invoke-MRF -Command @("donereset", "consoletype mrf reload $path") | Out-Null
                Start-Sleep -Seconds 1
                $printed = @(Get-MRFConsoleLines -After $logStart)
                if (-not ($printed -contains "mrf: no file is at $path, loose or in an archive: nothing to reload")) { return New-MRFResult fail "no error: $($printed -join '; ')" }
                if ($printed -match "^mrf: reload(ing|ed) ") { return New-MRFResult fail "it reloaded anyway: $($printed -join '; ')" }
                if (Test-MRFLine (Get-MRFProbe "done") "path $path") { return New-MRFResult fail "a reload was requested" }
                New-MRFResult pass ($printed -join "; ")
            }
        }
    }
    @{ Name = "console-reload-reference"; Row = "mrf reload <target>"; Scene = "Town"; Test = {
            $subject = Get-MRFSubject -Filter "MISC" -Place
            if (-not $subject) { return New-MRFResult skip "no clutter nearby" }
            Invoke-MRFConsole {
                $logStart = Get-MRFLogCount
                $result = Test-MRFSwap -Path $subject.Path -Probe "find $($subject.Id)|icemesh" -Reload @("consoletype mrf reload $($subject.Id)")
                $printed = Get-MRFConsoleLines -After $logStart
                if ($result.Status -eq "pass" -and -not ($printed -contains "mrf: reloaded the reference $($subject.Id)")) {
                    return New-MRFResult fail "the console did not print that it reloaded $($subject.Id): $($printed -join '; ')"
                }
                $result.Detail = "$($subject.Id) $($result.Detail)"
                $result
            }
        }
    }
    @{ Name = "console-reload-base"; Row = "mrf reload <target>"; Scene = "Town"; Test = {
            $subject = Get-MRFSubject -Filter "FURN"
            if (-not $subject) { return New-MRFResult skip "no furniture nearby" }
            Invoke-MRFConsole {
                $logStart = Get-MRFLogCount
                $result = Test-MRFSwap -Path $subject.Path -Probe "find $($subject.Id)|icemesh" -Reload @("consoletype mrf reload $($subject.Base)")
                $printed = Get-MRFConsoleLines -After $logStart
                if ($result.Status -eq "pass" -and -not ($printed -contains "mrf: reloaded the base $($subject.Base)")) {
                    return New-MRFResult fail "the console did not print that it reloaded $($subject.Base): $($printed -join '; ')"
                }
                $result.Detail = "$($subject.Id) base $($subject.Base): $($result.Detail)"
                $result
            }
        }
    }
    @{ Name = "console-reload-selected"; Row = "mrf reload"; Scene = "Town"; Test = {
            $subject = Get-MRFSubject -Filter "MISC" -Place
            if (-not $subject) { return New-MRFResult skip "no clutter nearby" }
            Invoke-MRFConsole {
                Invoke-MRF -Command "console prid $($subject.Id)" | Out-Null
                $logStart = Get-MRFLogCount
                $result = Test-MRFSwap -Path $subject.Path -Probe "find $($subject.Id)|icemesh" -Reload @("consoletype mrf reload")
                $printed = Get-MRFConsoleLines -After $logStart
                if ($result.Status -eq "pass" -and -not ($printed -contains "mrf: reloaded the reference $($subject.Id)")) {
                    return New-MRFResult fail "the console did not print that it reloaded $($subject.Id): $($printed -join '; ')"
                }
                $result.Detail = "$($subject.Id) $($result.Detail)"
                $result
            }
        }
    }
    @{ Name = "console-watch-mesh"; Row = "mrf watch <target>"; Covers = @("mrf unwatch <target>"); Scene = "Town"; Test = {
            Test-MRFConsoleWatch -Watch "consoletype mrf watch {path}" -Unwatch "consoletype mrf unwatch {path}" -Scope "mesh"
        }
    }
    @{ Name = "console-watch-reference"; Row = "mrf watch <target>"; Covers = @("mrf unwatch <target>"); Scene = "Town"; Test = {
            Test-MRFConsoleWatch -Watch "consoletype mrf watch {id}" -Unwatch "consoletype mrf unwatch {id}" -Scope "reference"
        }
    }
    @{ Name = "console-watch-base"; Row = "mrf unwatch <target>"; Covers = @("mrf watch <target>"); Scene = "Town"; Test = {
            Test-MRFConsoleWatch -Watch "consoletype mrf watch {base}" -Unwatch "consoletype mrf unwatch {base}" -Scope "base"
        }
    }
    @{ Name = "console-watch-selected"; Row = "mrf watch"; Covers = @("mrf unwatch"); Scene = "Town"; Test = {
            Test-MRFConsoleWatch -Watch @("console prid {id}", "consoletype mrf watch") -Unwatch @("console prid {id}", "consoletype mrf unwatch") -Scope "reference"
        }
    }
    @{ Name = "console-unwatch-selected"; Row = "mrf unwatch"; Scene = "Town"; Test = {
            # Watched by its form ID, unwatched as the selected reference: the same watch.
            Test-MRFConsoleWatch -Watch "consoletype mrf watch {id}" -Unwatch @("console prid {id}", "consoletype mrf unwatch") -Scope "reference"
        }
    }
    @{ Name = "console-unwatchall"; Row = "mrf unwatchall"; Covers = @("mrf watch <target>"); Scene = "Town"; Test = {
            Test-MRFConsoleWatch -Watch @("consoletype mrf watch {path}", "consoletype mrf watch {id}") -Unwatch "consoletype mrf unwatchall" -Scope "mesh" -Stopped "^mrf: no longer watching anything \([1-9]"
        }
    }
    @{ Name = "console-watch-unsupported"; Row = "mrf watch <target>"; Scene = "Town"; Test = {
            # A mesh the game does not read from a loose file: the console says why, path by path. Only in an archive,
            # for the static and for the reference; then the static's path served through the test plugin's stream,
            # which outranks any file, as a runtime patcher's does: the console names the plugin.
            $subject = Find-MRFReference -Filter "STAT" -Exclude "marker|fx|water|\.bto$" -First 40 | Where-Object {
                (Get-MRFProbe "loose $($_.Path)") -match " none$" -and (Get-MRFProbe "served $($_.Path)") -match " no$"
            } | Select-Object -First 1
            if (-not $subject) { return New-MRFResult skip "no static nearby without a loose file whose mesh was not served" }
            $path = $subject.Path
            Invoke-MRFConsole {
                $logStart = Get-MRFLogCount
                Invoke-MRF -Command @("consoletype mrf watch $path", "consoletype mrf watch $($subject.Id)") | Out-Null
                Start-Sleep -Milliseconds 500
                Invoke-MRF -Command @("serve $path|$path", "consoletype mrf watch $path") | Out-Null
                Start-Sleep -Milliseconds 500
                $printed = @(Get-MRFConsoleLines -After $logStart)
                # The reference may show addon nodes besides its mesh, each with its reason.
                $expected = @(
                    "^$([regex]::Escape("mrf: watching $path is unsupported: it is only in an archive, not a loose file"))$",
                    "^$([regex]::Escape("mrf: watching the reference $($subject.Id) is unsupported, as the game reads none of its meshes from a loose file: ")).*$([regex]::Escape("${path}: it is only in an archive, not a loose file"))",
                    "^$([regex]::Escape("mrf: watching $path is unsupported: the game reads it from a stream MRFTest.dll registered, which declined to watch it"))$"
                )
                $missing = @($expected | Where-Object { $pattern = $_; -not @($printed | Where-Object { $_ -match $pattern }).Count })
                if ($missing.Count) { return New-MRFResult fail "missing $($missing.Count) of the 3 messages -- printed: $($printed -join ' | ')" }
                New-MRFResult pass ($printed -join "; ")
            }
        }
    }
    @{ Name = "watch-provider"; Row = "MRF_RegisterWatchProvider"; Covers = @("MRF_NotifyStreamChanged", "MRF_UnregisterWatchProvider"); Scene = "Town"; Test = {
            # A path the game reads from a plugin's stream is watched through that plugin when it takes the watch. The
            # test plugin serves a static's mesh as a runtime patcher would, takes its watch, and says when the stream
            # changed; MRF reloads what watches the path. Declined, or with the provider gone, the watch is refused.
            $subject = Find-MRFReference -Filter "STAT" -Exclude "marker|fx|water|\.bto$" -First 40 | Where-Object {
                (Get-MRFProbe "loose $($_.Path)") -match " none$" -and (Get-MRFProbe "served $($_.Path)") -match " no$"
            } | Select-Object -First 1
            if (-not $subject) { return New-MRFResult skip "no static nearby without a loose file whose mesh was not served" }
            $path = $subject.Path
            $probe = "find $($subject.Id)|icemesh"
            $shows = { param($text) $text -match "(3rd|1st) [1-9]" }
            $replacement = Get-MRFReplacement
            try {
                Invoke-MRF -Command "serve $path|$path" | Out-Null
                $declined = Invoke-MRF -Command "watch $path"
                if ($declined -notmatch "MRF_WatchMesh\(.+\) = false") { return New-MRFResult fail "the provider declined, but the watch was taken: $declined" }
                $taken = Invoke-MRF -Command @("provide $path", "watch $path")
                if ($taken -notmatch "MRF_WatchMesh\(.+\) = true") { return New-MRFResult fail "the provider took the watch, but it returned: $taken" }
                if (-not (Test-MRFLine (Get-MRFProbe "provided") $path)) { return New-MRFResult fail "the provider was not asked to watch $path" }

                Invoke-MRF -Command @("donereset", "servechange $path|$replacement") | Out-Null
                if (-not (Wait-MRFProbe -Probe $probe -Until $shows -TimeoutSeconds 8)) { return New-MRFResult fail "the stream changed, but $($subject.Id) did not reload" }
                if (-not (Wait-MRFProbe -Probe "done" -Until { param($text) Test-MRFLine $text "path $path" } -TimeoutSeconds 4)) { return New-MRFResult fail "the reload was not reported done" }
                Invoke-MRF -Command "servechange $path|$path" | Out-Null
                if (-not (Wait-MRFProbe -Probe $probe -Until { param($text) -not (& $shows $text) } -TimeoutSeconds 8)) { return New-MRFResult fail "the stream changed back, but $($subject.Id) did not reload" }

                $unwatched = Invoke-MRF -Command "unwatch $path"
                if ($unwatched -notmatch "= true") { return New-MRFResult fail "unwatching returned: $unwatched" }
                if (Test-MRFLine (Get-MRFProbe "provided") $path) { return New-MRFResult fail "unwatched, the provider was not told" }
                $quiet = Invoke-MRF -Command "servechange $path|$replacement"
                if ($quiet -notmatch "MRF_NotifyStreamChanged\(.+\) = false") { return New-MRFResult fail "a change of an unwatched stream returned: $quiet" }
                Start-Sleep -Seconds 2
                if (& $shows (Get-MRFProbe $probe)) { return New-MRFResult fail "$($subject.Id) reloaded after the watch ended" }

                $stopped = Invoke-MRF -Command @("servechange $path|$path", "providerstop", "providerstop", "watch $path")
                if ($stopped -notmatch "Provider = true[\s\S]*Provider = false[\s\S]*MRF_WatchMesh\(.+\) = false") { return New-MRFResult fail "unregistering twice, then watching: $stopped" }
                $started = Invoke-MRF -Command @("providerstart", "providerstart")
                if ($started -notmatch "= true[\s\S]*= false") { return New-MRFResult fail "registering twice: $started" }
                New-MRFResult pass "$($subject.Id) reloaded on each change of the stream the provider took the watch of, not after; declined and unregistered, no watch"
            } finally {
                Invoke-MRF -Command @("unprovide $path", "unwatch $path", "providerstart", "servechange $path|$path", "mesh $path") | Out-Null
                Wait-MRFProbe -Probe $probe -Until { param($text) -not (& $shows $text) } | Out-Null
            }
        }
    }
    @{ Name = "console-watch-provided"; Row = "mrf watch <target>"; Covers = @("mrf unwatch <target>"); Scene = "Town"; Test = {
            # The console watches a path a plugin's stream serves through that plugin, and says so.
            $subject = Find-MRFReference -Filter "STAT" -Exclude "marker|fx|water|\.bto$" -First 40 | Where-Object {
                (Get-MRFProbe "loose $($_.Path)") -match " none$" -and (Get-MRFProbe "served $($_.Path)") -match " no$"
            } | Select-Object -First 1
            if (-not $subject) { return New-MRFResult skip "no static nearby without a loose file whose mesh was not served" }
            $path = $subject.Path
            $probe = "find $($subject.Id)|icemesh"
            $shows = { param($text) $text -match "(3rd|1st) [1-9]" }
            try {
                Invoke-MRFConsole {
                    Invoke-MRF -Command @("serve $path|$path", "provide $path") | Out-Null
                    $logStart = Get-MRFLogCount
                    Invoke-MRF -Command "consoletype mrf watch $path" | Out-Null
                    Start-Sleep -Milliseconds 500
                    $printed = @(Get-MRFConsoleLines -After $logStart)
                    $watching = "mrf: watching $path through the stream MRFTest.dll registered, which watches what it is made of; mrf unwatch $path stops"
                    if ($printed -notcontains $watching) { return New-MRFResult fail "not printed: $watching -- printed: $($printed -join ' | ')" }
                    Invoke-MRF -Command "servechange $path|$(Get-MRFReplacement)" | Out-Null
                    if (-not (Wait-MRFProbe -Probe $probe -Until $shows -TimeoutSeconds 8)) { return New-MRFResult fail "the stream changed, but $($subject.Id) did not reload" }
                    Start-Sleep -Milliseconds 500
                    $printed = @(Get-MRFConsoleLines -After $logStart)
                    if ($printed -notcontains "mrf: reloaded $path after its file changed") { return New-MRFResult fail "the reload was not printed: $($printed -join ' | ')" }
                    $logStart = Get-MRFLogCount
                    Invoke-MRF -Command "consoletype mrf unwatch $path" | Out-Null
                    Start-Sleep -Milliseconds 500
                    if ((Get-MRFConsoleLines -After $logStart) -notcontains "mrf: no longer watching $path") { return New-MRFResult fail "the unwatch was not printed" }
                    New-MRFResult pass $watching
                }
            } finally {
                Invoke-MRF -Command @("unprovide $path", "unwatch $path", "servechange $path|$path", "mesh $path") | Out-Null
                Wait-MRFProbe -Probe $probe -Until { param($text) -not (& $shows $text) } | Out-Null
            }
        }
    }
    @{ Name = "watch-file"; Row = "MRF_WatchFile"; Covers = @("MRF_UnwatchFile"); Scene = "Town"; Test = {
            # A file's changes reach its callback, its creation, a write and its removal alike, and reload nothing. The
            # file need not exist, nor have been there at startup: the callback reads the disk, not the game's index.
            $path = "meshes\mrftest\listen.nif"
            if ((Get-MRFProbe "loose $path") -match "exists$") { return New-MRFResult skip "a file is at $path" }
            $subject = Find-MRFReference -Filter "STAT" -Exclude "marker|fx|water|\.bto$" | Select-Object -First 1
            if (-not $subject) { return New-MRFResult skip "no static nearby to copy a mesh from" }
            $folder = (Get-MRFConfig).CommandFolder
            $first = Join-Path $folder "listen-first.nif"
            $second = Join-Path $folder "listen-second.nif"
            $countOf = { @((Get-MRFProbe "changes") -split "`n" | Where-Object { $_.Trim() -eq $path }).Count }
            try {
                Invoke-MRF -Command @("dump $($subject.Path)|$first", "dump $(Get-MRFReplacement)|$second", "changesreset", "donereset") | Out-Null
                $listening = Invoke-MRF -Command @("listen $path", "listen $path")
                if ($listening -notmatch "= true[\s\S]*= true") { return New-MRFResult fail "listening twice: $listening" }
                foreach ($step in @(@("writeloose $path|$first", 1, "created"), @("writeloose $path|$second", 2, "written"), @("removeloose $path", 3, "removed"))) {
                    Invoke-MRF -Command $step[0] | Out-Null
                    $deadline = (Get-Date).AddSeconds(5)
                    while ((& $countOf) -lt $step[1] -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 300 }
                    if ((& $countOf) -ne $step[1]) { return New-MRFResult fail "the file was $($step[2]), but the callback had $(& $countOf) changes, not $($step[1])" }
                }
                if (Test-MRFLine (Get-MRFProbe "done") "path $path") { return New-MRFResult fail "a change of a listened file reloaded" }
                $stopped = Invoke-MRF -Command @("unlisten $path", "unlisten $path")
                if ($stopped -notmatch "= true[\s\S]*= false") { return New-MRFResult fail "unlistening twice: $stopped" }
                Invoke-MRF -Command @("changesreset", "writeloose $path|$first") | Out-Null
                Start-Sleep -Seconds 2
                if ((& $countOf) -ne 0) { return New-MRFResult fail "the callback was called after MRF_UnwatchFile" }
                New-MRFResult pass "the callback had the file's creation, write and removal, and nothing after MRF_UnwatchFile"
            } finally {
                Invoke-MRF -Command @("unlisten $path", "removeloose $path") | Out-Null
            }
        }
    }
    @{ Name = "console-passes-on"; Row = "mrf"; Scene = "Town"; Test = {
            # A line that is not mrf goes on to the game's own command.
            Invoke-MRFConsole {
                Invoke-MRF -Command "console set gamehour to 13" | Out-Null
                Invoke-MRF -Command "consoletype set gamehour to 15" | Out-Null
                Start-Sleep -Seconds 1
                $hour = Get-MRFProbe "gamehour"
                Invoke-MRF -Command "console set gamehour to 12" | Out-Null
                if ($hour -ne "gamehour 15.00") { return New-MRFResult fail "the game hour did not change through the console: $hour" }
                New-MRFResult pass "set gamehour went on to the game: $hour"
            }
        }
    }
    @{ Name = "still-loading"; Row = "An object the model loader is still loading"; Scene = "Town"; Test = {
            Test-MRFReference -Filter "MISC" -Place -Reload @("console {id}.disable", "console {id}.enable", "mesh {path}")
        }
    }
    @{ Name = "addon-node"; Row = "Not in the table: addon nodes"; Scene = "Town"; Test = {
            $addons = @(Get-MRFForms -Type "ADDN" | Where-Object { $_.Path } | ForEach-Object { $_.Path })
            $loaded = (Get-MRFProbe "loaded").ToLower()
            # Master particle systems are addon nodes too; master-particles covers them.
            $masters = (Get-MRFProbe "masters").ToLower()
            $pick = { $addons | Where-Object { $loaded.Contains($_.Substring(7)) -and $_ -notmatch "marker" -and -not $masters.Contains($_.Substring(7)) } |
                    Select-Object -First 1 }
            $path = & $pick
            if (-not $path) {
                # Candles carry flame addon nodes.
                $candle = Get-MRFForms -Type "LIGH" -Filter "candle" | Where-Object { $_.Path -match "\.nif$" } | Select-Object -First 1
                if ($candle) {
                    Invoke-MRF -Command "console player.placeatme $($candle.Id)" | Out-Null
                    Start-Sleep -Seconds 3
                    $loaded = (Get-MRFProbe "loaded").ToLower()
                    $path = & $pick
                }
            }
            if (-not $path) { return New-MRFResult skip "every loaded addon node is a master particle system (master-particles covers them)" }
            $result = Test-MRFSwap -Path $path -Probe "find all|icemesh" -Shows { param($text) $text -match "count [1-9]" }
            $result.Detail = "$path`: $($result.Detail)"
            $result
        }
    }
    @{ Name = "sitting"; Row = "An object the player holds or an actor sits on"; Scene = "Town"; Test = {
            $chair = Find-MRFReference -Filter "FURN" -First 200 | Where-Object { (Split-Path $_.Path -Leaf) -match "chair|^\w*bench\d|stool" -and $_.Path -notmatch "marker|workbench" } |
                Select-Object -First 1
            if (-not $chair) {
                $form = Get-MRFForms -Type "FURN" -Filter "chair" | Where-Object { $_.Path -match "\.nif$" -and $_.Path -notmatch "marker" } | Select-Object -First 1
                if (-not $form) { return New-MRFResult skip "no chair form" }
                Invoke-MRF -Command "console player.placeatme $($form.Id)" | Out-Null
                Start-Sleep -Seconds 2
                $chair = Find-MRFReference -Filter "FURN" -Radius 1500 -First 50 | Where-Object { $_.Base -eq $form.Id } | Select-Object -First 1
            }
            if (-not $chair) { return New-MRFResult skip "no chair" }
            Invoke-MRF -Command "console $($chair.Id).activate player" | Out-Null
            if (-not (Wait-MRFProbe -Probe "state" -Until { param($text) $text -match "sit 3 " } -TimeoutSeconds 8)) {
                return New-MRFResult skip "the player did not sit down on $($chair.Path)"
            }
            Invoke-MRFServe -Path $chair.Path | Out-Null
            $whileSitting = Wait-MRFProbe -Probe "find $($chair.Id)|icemesh" -Until { param($text) $text -match "3rd [1-9]" } -TimeoutSeconds 4
            $state = Get-MRFProbe "state"
            if (Show-MRFGame) { Send-MRFKey -Scan $MRFDirectInput.W -HoldMilliseconds 400 }
            else { Invoke-MRF -Command "console player.moveto player" | Out-Null }
            Start-Sleep -Seconds 1
            Invoke-MRFRestore -Path $chair.Path | Out-Null
            if (-not $whileSitting) { return New-MRFResult fail "$($chair.Path) kept the old mesh while the player sat on it" }
            if ($state -notmatch "sit 3 ") { return New-MRFResult fail "$($chair.Path) reloaded but the player stood up: $state" }
            New-MRFResult pass "$($chair.Path) reloaded while the player sat on it, who stayed seated"
        }
    }
    @{ Name = "grabbed"; Row = "An object the player holds or an actor sits on"; Scene = "Town"; Test = {
            # An object the player holds reloads in the hand and stays held.
            $form = Get-MRFForms -Type "MISC" -Filter "lockpick" | Where-Object { $_.Path -match "\.nif$" } | Select-Object -First 1
            if (-not $form) { return New-MRFResult skip "no lockpick form" }
            Invoke-MRF -Command "console player.placeatme $($form.Id)" | Out-Null
            Start-Sleep -Seconds 2
            $subject = Find-MRFReference -Filter $form.Path.Substring(7) -Radius 1500 -First 20 | Where-Object { $_.Base -eq $form.Id } | Select-Object -First 1
            if (-not $subject) { return New-MRFResult skip "the lockpick did not appear" }
            Invoke-MRF -Command "grab $($subject.Id)|90" | Out-Null
            Start-Sleep -Seconds 1
            $held = Get-MRFProbe "grabbed"
            if ($held -notmatch "grabbed $($subject.Id)") { return New-MRFResult skip "the player did not keep hold of it: $held" }
            # Another clutter model with a body, as only a body can be held.
            $source = Get-MRFForms -Type "MISC" -Filter "clutter\common" | Where-Object { $_.Path -match "\.nif$" -and $_.Path -ne $subject.Path } |
                Select-Object -First 1
            if (-not $source) { return New-MRFResult skip "no other clutter model" }
            $before = ConvertTo-MRFContent (Get-MRFProbe "names $($subject.Id)")
            Invoke-MRFServe -Path $subject.Path -Source $source.Path | Out-Null
            $after = Wait-MRFProbe -Probe "names $($subject.Id)" -Until { param($text) (ConvertTo-MRFContent $text) -ne $before } -TimeoutSeconds 4
            Start-Sleep -Milliseconds 500
            $stillHeld = Get-MRFProbe "grabbed"
            Invoke-MRFRestore -Path $subject.Path | Out-Null
            Invoke-MRF -Command "console $($subject.Id).disable" | Out-Null
            if (-not $after) { return New-MRFResult fail "$($subject.Path): the held object kept the old mesh" }
            if ($stillHeld -notmatch "grabbed $($subject.Id)") { return New-MRFResult fail "the object reloaded but the player let go of it: $stillHeld" }
            New-MRFResult pass "$($subject.Path) reloaded in the player's hand"
        }
    }
    @{ Name = "hazard"; Row = "Hazards"; Scene = "Town"; Test = {
            Invoke-MRF -Command "console player.placeatme $($MRFForms.Hazard)" | Out-Null
            Start-Sleep -Seconds 2
            $result = Test-MRFReference -Filter "HAZD" -Exclude "^$"
            $hazard = Find-MRFReference -Filter "HAZD"
            if ($hazard) { Invoke-MRF -Command "console $($hazard.Id).disable" | Out-Null }
            $result
        }
    }
    @{ Name = "destruction-damaged"; Row = "An object showing a damaged stage"; Scene = "Town"; Test = {
            $web = New-MRFWeb
            if (-not $web) { return New-MRFResult skip "the web did not appear" }
            $id = $web.Id
            $stagePath = $web.Stages[0]
            Invoke-MRF -Command @("console $id.damageobject 100", "console $id.damageobject 100") | Out-Null
            Start-Sleep -Seconds 2
            $result = Test-MRFSwap -Path $stagePath -Probe "find $id|icemesh"
            Invoke-MRF -Command "console $id.disable" | Out-Null
            $result.Detail = "$id $stagePath`: $($result.Detail)"
            $result
        }
    }
    @{ Name = "destruction-preload"; Row = "Destruction stages a base preloads"; Scene = "Town"; Test = {
            $web = New-MRFWeb
            if (-not $web) { return New-MRFResult skip "the web did not appear" }
            $id = $web.Id
            $stagePath = $web.Stages[0]
            # Reloaded before the damage: the stage the base preloaded has to be the new one.
            Invoke-MRFServe -Path $stagePath | Out-Null
            Start-Sleep -Seconds 1
            Invoke-MRF -Command @("console $id.damageobject 100", "console $id.damageobject 100") | Out-Null
            $after = Wait-MRFProbe -Probe "find $id|icemesh" -Until { param($text) $text -match "3rd [1-9]" }
            Invoke-MRFRestore -Path $stagePath | Out-Null
            Invoke-MRF -Command "console $id.disable" | Out-Null
            if (-not $after) { return New-MRFResult fail "$id broke into the old stage $stagePath" }
            New-MRFResult pass "$id broke into the new $stagePath"
        }
    }
    @{ Name = "placed-water"; Row = "Placed water"; Scene = "Town"; Test = {
            $water = Get-MRFProbeLines "water" | Where-Object { $_ -match "water ref .* temp=False" }
            if (-not $water) { return New-MRFResult skip "no placed water nearby" }
            Test-MRFWater (Test-MRFChange -Path "meshes\water\water2048.nif" -Probe "water" -Source "meshes\water\defaultproceduralwater.nif")
        }
    }
    @{ Name = "water-templates"; Row = "Water templates"; Scene = "Town"; Test = {
            Test-MRFWater (Test-MRFChange -Path "meshes\water\defaultwaterripples.nif" -Probe "water" -Source "meshes\water\water2048.nif")
        }
    }
    @{ Name = "master-particles"; Row = "Master particle systems"; Scene = "Town"; Test = {
            $rows = @(Get-MRFProbeLines "masters" | Where-Object { $_ -match "emitters [1-9]" })
            if (-not $rows) { return New-MRFResult skip "no master particle system with emitters nearby" }
            $all = @(Get-MRFProbeLines "masters" | ForEach-Object { if ($_ -match "index \d+ (\S+\.nif) ") { ConvertTo-MRFMeshPath $Matches[1] } })
            $path = if ($rows[0] -match "index \d+ (\S+\.nif) ") { ConvertTo-MRFMeshPath $Matches[1] }
            # A master is its model's root, named as the file: the source's name on it shows the new model.
            $source = $all | Where-Object { $_ -ne $path } | Select-Object -First 1
            $sourceName = [regex]::Escape("'" + (Split-Path $source -Leaf))
            $result = Test-MRFSwap -Path $path -Probe "master $path" -Source $source -Shows { param($text) $text -match $sourceName }.GetNewClosure()
            if ($result.Status -eq "fail") { $result.Detail += "; " + (Get-MRFProbe "masterholders $path") }
            $result.Detail = "$path from $source`: $($result.Detail)"
            $result
        }
    }
    @{ Name = "particle-pool"; Row = "Not in the table: session preloads"; Scene = "Town"; Test = {
            $rows = @(Get-MRFProbeLines "poolpaths" | Where-Object { $_ -match "^\s+\S+\.nif " -and $_ -notmatch "watersplash" })
            if (-not $rows) { return New-MRFResult skip "no pool entry with a known path" }
            $path = ConvertTo-MRFMeshPath (($rows[0].Trim() -split " ")[0])
            Test-MRFChange -Path $path -Probe "poolpaths" -Source (Get-MRFReplacement)
        }
    }
    @{ Name = "sky-atmosphere"; Row = "Atmosphere and clouds"; Scene = "Town"; Test = {
            Test-MRFChange -Path "meshes\sky\atmosphere.nif" -Probe "sky" -Source "meshes\sky\clouds.nif"
        }
    }
    @{ Name = "sky-clouds"; Row = "Atmosphere and clouds"; Scene = "Town"; Test = {
            Test-MRFChange -Path "meshes\sky\clouds.nif" -Probe "sky" -Source "meshes\sky\atmosphere.nif"
        }
    }
    @{ Name = "sky-stars"; Row = "Stars"; Scene = "Town"; Test = {
            Test-MRFChange -Path "meshes\sky\stars.nif" -Probe "sky" -Source "meshes\sky\clouds.nif"
        }
    }
    @{ Name = "sky-aurora"; Row = "Aurora"; Scene = "Town"; Test = {
            $weather = if ((Get-MRFProbe "sky") -match "weather ([0-9A-F]{8})") { $Matches[1] }
            $auroras = @(Get-MRFProbeLines "weathers" | ForEach-Object { if ($_ -match "^\s+([0-9A-F]{8}) flags \S+ (.+)$") { [pscustomobject]@{ Id = $Matches[1]; Path = ConvertTo-MRFMeshPath $Matches[2] } } })
            $aurora = $auroras | Where-Object { $_.Id -eq $MRFForms.AuroraWeather } | Select-Object -First 1
            $source = $auroras | Where-Object { $_.Path -ne $aurora.Path } | Select-Object -First 1
            if (-not $aurora -or -not $source) { return New-MRFResult skip "no two aurora models" }
            Invoke-MRF -Command @("console fw $($aurora.Id)", "console set gamehour to 23") | Out-Null
            Start-Sleep -Seconds 5
            $result = Test-MRFChange -Path $aurora.Path -Probe "sky" -Source $source.Path
            Invoke-MRF -Command @("console fw $weather", "console set gamehour to 12") | Out-Null
            $result
        }
    }
    @{ Name = "map-clouds"; Row = "World map cloud bank"; Scene = "Town"; Test = {
            if ((Get-MRFProbe "mapclouds") -match "null") { return New-MRFResult skip "the world map was not opened yet" }
            Test-MRFChange -Path "meshes\sky\skyrimworldmapcloudbank.nif" -Probe "mapclouds" -Source "meshes\sky\clouds.nif"
        }
    }
    @{ Name = "export-loaded-sky"; Row = "MRF_ForEachLoadedModel"; Scene = "Town"; Test = {
            # The aurora and the world map's cloud bank are shown and reloaded, so the export lists them.
            $missing = @()
            $loaded = Get-MRFProbe "loaded sky\"
            if ((Get-MRFProbe "mapclouds") -notmatch "null" -and $loaded -notmatch "worldmapcloudbank") { $missing += "the map cloud bank" }
            if ((Get-MRFProbe "sky") -match "aurora root 0x" -and $loaded -notmatch "aurora|sky\\[^\s]+\.nif form") { $missing += "the aurora" }
            if ($missing.Count) { return New-MRFResult fail "not listed: $($missing -join ', ')`n$loaded" }
            New-MRFResult pass ($loaded -replace "`n", ";")
        }
    }

    # ---- Actors
    @{ Name = "npc-armor"; Row = "Armor and weapon parts"; Scene = "Town"; Test = {
            param($run)
            $actor = Select-MRFActor $run
            if (-not $actor) { return New-MRFResult skip "no actor nearby" }
            # The torso first: most armor sets have another torso model of the kind, fewer have another helmet.
            $parts = @(Get-MRFPartPaths "ref $($actor.Id)" | Where-Object { $_ -match "\\(armor|clothes)\\" })
            $part = @($parts | Where-Object { $_ -match "cuirass|body|outfit|robes|torso" }) + $parts | Select-Object -First 1
            if (-not $part) { return New-MRFResult skip "$($actor.Name) wears no armor part" }
            $map = Get-MRFArmorSource $part
            if (-not $map) { return New-MRFResult skip "no other armor model like $part" }
            $result = Test-MRFChange -Path @($map.Keys) -SourceMap $map -Probe "ref $($actor.Id)" -TimeoutSeconds 8
            $result.Detail = "$($actor.Name) $part from $(@($map.Values)[0]): $($result.Detail)"
            $result
        }
    }
    @{ Name = "npc-weapon"; Row = "Armor and weapon parts"; Scene = "Town"; Test = {
            $actor = Get-MRFActors | Where-Object { $_.IsHigh -and (Get-MRFPartPaths "ref $($_.Id)") -match "\\weapons\\" } | Select-Object -First 1
            if (-not $actor) { return New-MRFResult skip "no actor with a weapon nearby" }
            $part = Get-MRFPartPaths "ref $($actor.Id)" | Where-Object { $_ -match "\\weapons\\" } | Select-Object -First 1
            Test-MRFSwap -Path $part -Probe "find $($actor.Id)|icemesh"
        }
    }
    @{ Name = "npc-weapon-drawn"; Row = "Armor and weapon parts"; Scene = "Town"; Test = {
            param($run)
            # An actor in combat draws its weapon without anyone's input.
            $actor = Select-MRFFighter $run "npc-weapon-drawn"
            if (-not $actor) { return New-MRFResult skip "no actor nearby" }
            $drawn = Enter-MRFCombat $actor.Id
            $part = Get-MRFPartPaths "ref $($actor.Id)" | Where-Object { $_ -match "\\weapons\\" } | Select-Object -First 1
            $result = if (-not $drawn) { New-MRFResult skip "$($actor.Name) did not draw" }
            elseif (-not $part) { New-MRFResult skip "$($actor.Name) has no weapon" }
            else { Test-MRFSwap -Path $part -Probe "find $($actor.Id)|icemesh" }
            Exit-MRFCombat $actor.Id
            $result
        }
    }
    @{ Name = "weapon-enchantment-art"; Row = "Art effects on references"; Scene = "Town"; Test = {
            param($run)
            $weapon = Get-MRFForms -Type "WEAP" -Filter "of embers" | Select-Object -First 1
            $actor = Select-MRFFighter $run "weapon-enchantment-art"
            if (-not $weapon -or -not $actor) { return New-MRFResult skip "no enchanted weapon form or no actor" }
            Invoke-MRF -Command @("console $($actor.Id).additem $($weapon.Id) 1", "console $($actor.Id).equipitem $($weapon.Id)") | Out-Null
            Start-Sleep -Seconds 2
            $drawn = Enter-MRFCombat $actor.Id
            $line = Get-MRFProbeLines "effects target $($actor.Id)" | Where-Object { $_ -match "model art [0-9A-F]{8} \S" } | Select-Object -First 1
            $result = if (-not $drawn) { New-MRFResult skip "$($actor.Name) did not draw" }
            elseif (-not $line) { New-MRFResult skip "the enchantment shows no art: $((Get-MRFProbeLines "effects target $($actor.Id)") -join ' / ')" }
            else {
                $path = if ($line -match "model art [0-9A-F]{8} (\S.+?\.nif) ") { ConvertTo-MRFMeshPath $Matches[1] }
                Test-MRFSwap -Path $path -Probe "effects target $($actor.Id)" -Shows { param($text) $text -cmatch "IceMesh" }
            }
            Exit-MRFCombat $actor.Id
            $result
        }
    }
    @{ Name = "npc-casting-art"; Row = "Casting art on readied hands"; Scene = "Town"; Test = {
            param($run)
            $actor = Select-MRFFighter $run "npc-casting-art"
            if (-not $actor) { return New-MRFResult skip "no actor nearby" }
            Invoke-MRF -Command @("console $($actor.Id).addspell $($MRFForms.Flames)", "equipspell $($MRFForms.Flames)|$($actor.Id)|right",
                "equipspell $($MRFForms.Flames)|$($actor.Id)|left") | Out-Null
            $drawn = Enter-MRFCombat $actor.Id
            $art = Get-MRFProbeLines "casting $($actor.Id)" | ForEach-Object { if ($_ -match "art [0-9A-F]{8} (\S.+?\.nif) ") { ConvertTo-MRFMeshPath $Matches[1] } } | Select-Object -First 1
            $result = if (-not $drawn) { New-MRFResult skip "$($actor.Name) did not ready its hands" }
            elseif (-not $art) { New-MRFResult skip "$($actor.Name) shows no casting art" }
            else { Test-MRFSwap -Path $art -Probe "casting $($actor.Id)" -Shows { param($text) $text -cmatch "IceMesh" } }
            Exit-MRFCombat $actor.Id
            $result
        }
    }
    @{ Name = "player-weapon"; Row = "Armor and weapon parts"; Scene = "Town"; Test = {
            $part = Get-MRFEquippedPart -Item $MRFForms.IronSword -Filter "\\weapons\\iron\\"
            if (-not $part) { return New-MRFResult fail "the iron sword shows no part" }
            Test-MRFSwap -Path $part -Probe "find 00000014|icemesh"
        }
    }
    @{ Name = "player-weapon-drawn"; Row = "Armor and weapon parts"; Scene = "Town"; Test = {
            $part = Get-MRFEquippedPart -Item $MRFForms.IronSword -Filter "\\weapons\\iron\\"
            if (-not (Invoke-MRFHands $true)) { return New-MRFResult skip "drawing needs the game in the foreground" }
            $result = Test-MRFSwap -Path $part -Probe "find 00000014|icemesh"
            [void](Invoke-MRFHands $false)
            $result
        }
    }
    @{ Name = "player-shield"; Row = "Armor and weapon parts"; Scene = "Town"; Test = {
            $part = Get-MRFEquippedPart -Item $MRFForms.IronShield -Filter "shield"
            if (-not $part) { return New-MRFResult fail "the iron shield shows no part" }
            $map = Get-MRFArmorSource $part
            if (-not $map) { return New-MRFResult skip "no other shield model" }
            Test-MRFChange -Path @($map.Keys) -SourceMap $map -Probe "ref 00000014" -TimeoutSeconds 8
        }
    }
    @{ Name = "player-helmet"; Row = "Armor and weapon parts"; Scene = "Town"; Test = {
            $part = Get-MRFEquippedPart -Item $MRFForms.IronHelmet -Filter "helmet"
            if (-not $part) { return New-MRFResult fail "the iron helmet shows no part" }
            $map = Get-MRFArmorSource $part
            if (-not $map) { return New-MRFResult skip "no other helmet model" }
            Test-MRFChange -Path @($map.Keys) -SourceMap $map -Probe "ref 00000014" -TimeoutSeconds 8
        }
    }
    @{ Name = "player-quiver"; Row = "Armor and weapon parts"; Scene = "Town"; Test = {
            Invoke-MRF -Command @("console player.additem $($MRFForms.IronArrow) 20", "console player.equipitem $($MRFForms.IronArrow)") | Out-Null
            # The quiver is the arrows' own model on the quiver slot.
            [void](Get-MRFEquippedPart -Item $MRFForms.HuntingBow -Filter "bow")
            $part = Get-MRFPartPaths "ref 00000014" | Where-Object { $_ -match "arrow" } | Select-Object -First 1
            if (-not $part) { return New-MRFResult skip "the quiver shows no part" }
            Test-MRFSwap -Path $part -Probe "find 00000014|icemesh"
        }
    }
    @{ Name = "nocked-arrow"; Row = "Armor and weapon parts"; Scene = "Town"; Test = {
            Invoke-MRF -Command @("console player.additem $($MRFForms.IronArrow) 20", "console player.equipitem $($MRFForms.IronArrow)") | Out-Null
            [void](Get-MRFEquippedPart -Item $MRFForms.HuntingBow -Filter "bow")
            if (-not (Invoke-MRFHands $true)) { return New-MRFResult skip "drawing needs the game in the foreground" }
            $arrow = if ((Get-MRFProbe "form $($MRFForms.IronArrow)") -match "model (\S+\.nif)") { ConvertTo-MRFMeshPath $Matches[1] }
            Set-MRFMouseButton Left
            Start-Sleep -Seconds 2
            $before = Get-MRFProbe "find 00000014|icemesh"
            Invoke-MRFServe -Path $arrow | Out-Null
            $after = Wait-MRFProbe -Probe "find 00000014|icemesh" -Until { param($text) $text -match "(3rd|1st) [1-9]" } -TimeoutSeconds 4
            Set-MRFMouseButton Left -Up
            Start-Sleep -Seconds 1
            Invoke-MRFRestore -Path $arrow | Out-Null
            [void](Invoke-MRFHands $false)
            if (-not $after) { return New-MRFResult fail "$arrow`: the nocked arrow kept the old mesh ($before)" }
            New-MRFResult pass "$arrow on the drawn bow"
        }
    }
    @{ Name = "player-first-person"; Row = "Armor and weapon parts"; Scene = "Town"; Test = {
            # The weapon, as a first-person armor part is skinned to the first-person skeleton and takes no other mesh.
            $part = Get-MRFEquippedPart -Item $MRFForms.IronSword -Filter "\\weapons\\iron\\"
            Invoke-MRF -Command "camera first" | Out-Null
            Start-Sleep -Seconds 2
            $result = Test-MRFSwap -Path $part -Probe "find 00000014|icemesh" -Shows { param($text) $text -match "1st [1-9]" }
            Invoke-MRF -Command "camera third" | Out-Null
            $result
        }
    }
    @{ Name = "facegen"; Row = "Facegen heads"; Scene = "Town"; Test = {
            param($run)
            $actor = Select-MRFActor $run "facegen" -NeedsFacegen
            if (-not $actor) { return New-MRFResult skip "no actor nearby" }
            $facegen = if ((Get-MRFProbe "headparts $($actor.Id)") -match "facegen (\S+\.nif)") { $Matches[1] }
            $edit = Edit-MRFTexturePath -Path $facegen -Folder $run.Folder
            if (-not $edit) { return New-MRFResult skip "$facegen has no texture path" }
            $result = Test-MRFSwap -Path $facegen -Source "file:$($edit.File)" -Probe "face $($actor.Id)" `
                -Shows ([scriptblock]::Create("param(`$text) `$text.IndexOf('$($edit.Marker.Replace("'", "''"))', [StringComparison]::OrdinalIgnoreCase) -ge 0"))
            $result.Detail = "$($actor.Name) $facegen`: $($result.Detail)"
            $result
        }
    }
    @{ Name = "facegen-far"; Row = "Facegen heads"; Scene = "Town"; Test = {
            param($run)
            $actor = Select-MRFActor $run "facegen-far" -NeedsFacegen
            if (-not $actor) { return New-MRFResult skip "no actor nearby" }
            $facegen = if ((Get-MRFProbe "headparts $($actor.Id)") -match "facegen (\S+\.nif)") { $Matches[1] }
            $edit = Edit-MRFTexturePath -Path $facegen -Folder $run.Folder
            if (-not $edit) { return New-MRFResult skip "$facegen has no texture path" }
            Invoke-MRF -Command "movemiddle $($actor.Id)" | Out-Null
            Invoke-MRFServe -Path $facegen -Source "file:$($edit.File)" | Out-Null
            Start-Sleep -Seconds 2
            $marker = $edit.Marker
            $far = (Get-MRFProbe "face $($actor.Id)").IndexOf($marker, [StringComparison]::OrdinalIgnoreCase) -ge 0
            Invoke-MRF -Command "movehigh $($actor.Id)" | Out-Null
            $near = Wait-MRFProbe -Probe "face $($actor.Id)" -Until { param($text) $text.IndexOf($marker, [StringComparison]::OrdinalIgnoreCase) -ge 0 }.GetNewClosure() -TimeoutSeconds 8
            Invoke-MRFRestore -Path $facegen | Out-Null
            if (-not $far) { return New-MRFResult fail "$($actor.Name) kept the old head while far away" }
            if (-not $near) { return New-MRFResult fail "$($actor.Name) kept the old head after coming close" }
            New-MRFResult pass "$($actor.Name): new head while far away and after coming close"
        }
    }
    @{ Name = "head-parts"; Row = "Heads built from head parts"; Scene = "Town"; Test = {
            $hair = Get-MRFProbeLines "headparts 00000014" | ForEach-Object { if ($_ -match "type 3 (\S.+\.nif)$") { ConvertTo-MRFMeshPath $Matches[1] } } | Select-Object -First 1
            if (-not $hair) { return New-MRFResult skip "the player has no hair part" }
            $source = Get-MRFSpareFormPath -Type "HDPT" -Filter "hair" -Not $hair
            Test-MRFChange -Path $hair -Probe "face 00000014" -Source $source -TimeoutSeconds 8
        }
    }
    @{ Name = "head-morphs"; Row = "Head part morphs"; Scene = "Town"; Test = {
            # A head part's morphs load through the face morph database. Reloading one has the player's head built
            # again and the database read the file again: a new entry, and a new face node.
            $morph = Get-MRFProbeLines "headparts 00000014" | ForEach-Object { if ($_ -match "morph 1 [0-9A-F]{8} (\S.+\.tri)$") { ConvertTo-MRFMeshPath $Matches[1] } } | Select-Object -First 1
            if (-not $morph) { return New-MRFResult skip "the player's head parts have no morph file" }
            $entry = Get-MRFProbe "trientry $morph"
            if ($entry -match " none$") { return New-MRFResult skip "$morph is not loaded: $entry" }
            $old = if ($entry -match "tri entry .+? (0x[0-9a-f]+) state") { $Matches[1] }
            $face = Get-MRFProbe "face 00000014"
            Invoke-MRF -Command "mesh $morph" | Out-Null
            $after = Wait-MRFProbe -Probe "trientry $morph" -Until { param($text) $text -match "tri entry .+? (0x[0-9a-f]+) state" -and $Matches[1] -ne $old } -TimeoutSeconds 6
            $newFace = Get-MRFProbe "face 00000014"
            if (-not $after) { return New-MRFResult fail "the face morph database kept its entry: $(Get-MRFProbe "trientry $morph")" }
            if ($newFace -eq $face) { return New-MRFResult fail "the head was not built again" }
            New-MRFResult pass "$morph read again"
        }
    }
    @{ Name = "skeleton"; Row = "Skeletons"; Scene = "Town"; Test = {
            param($run)
            $actor = Select-MRFActor $run "skeleton"
            if (-not $actor) { return New-MRFResult skip "no actor nearby" }
            $paths = @("meshes\actors\character\character assets\skeleton.nif", "meshes\actors\character\character assets female\skeleton_female.nif")
            Test-MRFSwap -Path $paths -Probe "ref $($actor.Id)" -Source "meshes\actors\character\character assets\skeletonbeast.nif" `
                -Shows { param($text) $text -match "'skeletonBeast" } -TimeoutSeconds 8
        }
    }
    @{ Name = "skeleton-dead"; Row = "Skeletons"; Scene = "Town"; Test = {
            param($run)
            $actor = Select-MRFActor $run "skeleton-dead"
            if (-not $actor) { return New-MRFResult skip "no actor nearby" }
            Invoke-MRF -Command "kill $($actor.Id)" | Out-Null
            Start-Sleep -Seconds 3
            $paths = @("meshes\actors\character\character assets\skeleton.nif", "meshes\actors\character\character assets female\skeleton_female.nif")
            $result = Test-MRFSwap -Path $paths -Probe "ref $($actor.Id)" -Source "meshes\actors\character\character assets\skeletonbeast.nif" `
                -Shows { param($text) $text -match "'skeletonBeast" } -TimeoutSeconds 12
            Invoke-MRF -Command "resurrect $($actor.Id)" | Out-Null
            $result
        }
    }
    @{ Name = "skeleton-dead-pose"; Row = "Skeletons"; Scene = "Town"; Test = {
            # A dead body through a skeleton reload, measured from the reference, which the reload does not move: it comes
            # back dead and lying, and the case reports how far it shifted from where it lay.
            param($run)
            $bone = "NPC Head [Head]"
            $pattern = "at (\S+) (\S+) (\S+) \(reference at (\S+) (\S+) (\S+),.* dead (\w+)\)"
            # An actor that dies and falls: an essential one only kneels, so up to three are tried.
            $actor = $null
            foreach ($try in 1..3) {
                $candidate = Select-MRFActor $run "skeleton-dead-pose"
                if (-not $candidate) { break }
                # Killed in its ragdoll: knocked down first, as a dead body lies (a kill alone leaves it standing).
                Invoke-MRF -Command "knock $($candidate.Id)|2" | Out-Null
                Start-Sleep -Milliseconds 500
                Invoke-MRF -Command "kill $($candidate.Id)" | Out-Null
                Start-Sleep -Seconds 4
                $probe = Get-MRFProbe "bone $($candidate.Id)|$bone"
                if ($probe -match $pattern -and $Matches[7] -eq "True" -and ([double]$Matches[3] - [double]$Matches[6]) -lt 60) { $actor = $candidate; break }
                Invoke-MRF -Command "resurrect $($candidate.Id)" | Out-Null
            }
            if (-not $actor) { return New-MRFResult skip "no actor nearby died and fell" }
            $offsetOf = { param($text)
                if ($text -notmatch $pattern) { return $null }
                @(([double]$Matches[1] - [double]$Matches[4]), ([double]$Matches[2] - [double]$Matches[5]), ([double]$Matches[3] - [double]$Matches[6]))
            }
            $distance = { param($a, $b) [math]::Sqrt([math]::Pow($a[0] - $b[0], 2) + [math]::Pow($a[1] - $b[1], 2) + [math]::Pow($a[2] - $b[2], 2)) }
            # The body at rest: a ragdoll can slide or roll for a while, which is not the reload's doing.
            $was = $null
            foreach ($try in 1..10) {
                $before = Get-MRFProbe "bone $($actor.Id)|$bone"
                $now = & $offsetOf $before
                if (-not $now) { break }
                if ($was -and (& $distance $now $was) -lt 1) { break }
                $was = $now
                Start-Sleep -Seconds 1
            }
            $was = & $offsetOf $before
            $isDead = $before -match "dead True\)"
            if (-not $was -or -not $isDead -or $was[2] -gt 60) {
                Invoke-MRF -Command "resurrect $($actor.Id)" | Out-Null
                return New-MRFResult skip "$($actor.Name) did not die and fall (an essential actor kneels): $before"
            }
            $root = if ($before -match "bone (0x[0-9a-f]+)") { $Matches[1] }
            Invoke-MRF -Command @("mesh meshes\actors\character\character assets\skeleton.nif", "mesh meshes\actors\character\character assets female\skeleton_female.nif") | Out-Null
            $after = Wait-MRFProbe -Probe "bone $($actor.Id)|$bone" -Until { param($text) $text -match "bone (0x[0-9a-f]+)" -and $Matches[1] -ne $root } -TimeoutSeconds 6
            # At rest again: the new ragdoll falls from the new skeleton's pose (the row's caveat).
            $last = $null
            foreach ($try in 1..10) {
                Start-Sleep -Seconds 1
                $settled = Get-MRFProbe "bone $($actor.Id)|$bone"
                $now = & $offsetOf $settled
                if (-not $now) { break }
                if ($last -and (& $distance $now $last) -lt 1) { break }
                $last = $now
            }
            Invoke-MRF -Command "resurrect $($actor.Id)" | Out-Null
            if (-not $after) { return New-MRFResult fail "the skeleton did not reload: $before" }
            $now = & $offsetOf $settled
            if (-not $now) { return New-MRFResult fail "no head bone after the reload: $settled" }
            # The row's caveat: the body is posed again but shifts. It has to stay dead and lying on the ground.
            $moved = & $distance $now $was
            if ($settled -notmatch "dead True\)") { return New-MRFResult fail "the body came back alive: $settled" }
            if ($now[2] -gt 60) { return New-MRFResult fail "the body came back standing: $settled" }
            $kept = if ($moved -le 20) { "kept its pose" } else { "lies again, shifted (the row's caveat)" }
            New-MRFResult pass "$($actor.Name) $kept`: moved $([math]::Round($moved, 1)) units from its reference"
        }
    }
    @{ Name = "riding"; Row = "An actor riding a horse"; Scene = "Town"; Test = {
            # The player mounts a horse placed next to it (activating it mounts), then the horse's skeleton reloads.
            $horse = Get-MRFForms -Type "NPC_" -Filter "horse" | Where-Object { $_.Name -eq "Horse" } | Select-Object -First 1
            if (-not $horse) { return New-MRFResult skip "no horse form" }
            Invoke-MRF -Command "console player.placeatme $($horse.Id)" | Out-Null
            Start-Sleep -Seconds 3
            $ref = Get-MRFActors 1500 | Where-Object { $_.Npc -eq $horse.Id } | Select-Object -First 1
            if (-not $ref) { return New-MRFResult skip "the horse did not appear" }
            Invoke-MRF -Command "console $($ref.Id).activate player" | Out-Null
            $isMounted = [bool](Wait-MRFProbe -Probe "state" -Until { param($text) $text -match "sit [1-9]" } -TimeoutSeconds 8)
            $skeleton = if ((Get-MRFProbe "ref $($ref.Id)") -match "3D 0x[0-9a-f]+'([^']+)'") { $Matches[1] }
            $path = "meshes\actors\horse\character assets\skeleton.nif"
            # The horse's animation needs its own bones, so the skeleton reloads with the same bytes: the horse gets a new
            # 3D (another root) and keeps its rider.
            $result = if (-not $isMounted) { New-MRFResult skip "the player did not mount" }
            else { Test-MRFChange -Path $path -Probe "ref $($ref.Id)" -Source $path -Pointers -TimeoutSeconds 8 }
            if ($result.Status -eq "pass" -and (Get-MRFProbe "state") -notmatch "sit [1-9]") {
                $result = New-MRFResult fail "the horse reloaded but the player is no longer mounted"
            }
            $state = Get-MRFProbe "state"
            # Off the horse before it goes: a player left in the horse camera on a disabled horse crashes at the next
            # travel (the camera reads the horse's process).
            Invoke-MRF -Command "dismount 00000014" | Out-Null
            if (-not (Wait-MRFProbe -Probe "state" -Until { param($text) $text -match "sit 0" } -TimeoutSeconds 8)) {
                $result = New-MRFResult fail "the player did not dismount after the case: $(Get-MRFProbe 'state')"
            }
            Invoke-MRF -Command @("console player.moveto player", "console $($ref.Id).disable") | Out-Null
            Start-Sleep -Seconds 2
            $result.Detail += "; horse root '$skeleton', after: $state"
            $result
        }
    }
    @{ Name = "skeleton-first-person"; Row = "Skeletons"; Scene = "Town"; Test = {
            Test-MRFSwap -Path "meshes\actors\character\_1stperson\skeleton.nif" -Probe "find 00000014|tail" `
                -Source "meshes\actors\character\character assets\skeletonbeast.nif" -Shows { param($text) $text -match "1st [1-9]" } -TimeoutSeconds 8
        }
    }
    @{ Name = "animation-object"; Row = "Animation objects"; Scene = "Town"; Test = {
            $entry = Get-MRFProbeLines "animobjects" | Where-Object { $_ -match "object [0-9A-F]{8} (\S.+?\.nif) visible True 3D 0x" } | Select-Object -First 1
            if (-not $entry) { return New-MRFResult skip "no actor holds an animation object" }
            $owner = ($entry.Trim() -split " ")[0]
            $path = if ($entry -match "object [0-9A-F]{8} (\S.+?\.nif) ") { ConvertTo-MRFMeshPath $Matches[1] }
            Test-MRFSwap -Path $path -Probe "animobjects $owner" -Shows { param($text) $text -cmatch "IceMesh" }
        }
    }
    @{ Name = "dismemberment"; Row = "Not in the table: dismembered limbs"; Scene = "Town"; Test = {
            param($run)
            $actor = Select-MRFActor $run "dismemberment"
            if (-not $actor) { return New-MRFResult skip "no actor nearby" }
            Invoke-MRF -Command @("kill $($actor.Id)") | Out-Null
            Start-Sleep -Seconds 2
            Invoke-MRF -Command "decapitate $($actor.Id)" | Out-Null
            Start-Sleep -Seconds 2
            $limbs = @(Get-MRFProbeLines "bodyparts $($actor.Id)" | ForEach-Object { if ($_ -match "part (.+) limb (\S.+\.nif)$") { [pscustomobject]@{ Part = $Matches[1]; Path = ConvertTo-MRFMeshPath $Matches[2] } } })
            $limb = $limbs | Where-Object { $_.Part -match "head" } | Select-Object -First 1
            # A limb model is skinned, so another limb of the race stands in for it.
            $source = $limbs | Where-Object { $limb -and $_.Path -ne $limb.Path } | Select-Object -First 1
            if (-not $limb -or -not $source) {
                Invoke-MRF -Command "resurrect $($actor.Id)" | Out-Null
                return New-MRFResult skip "the race has no head limb model and another limb model"
            }
            $limb = $limb.Path
            $result = Test-MRFChange -Path $limb -Source $source.Path -Probe "names $($actor.Id)" -TimeoutSeconds 8
            Invoke-MRF -Command "resurrect $($actor.Id)" | Out-Null
            $result.Detail = "$($actor.Name) $limb`: $($result.Detail)"
            $result
        }
    }
    @{ Name = "decapitation"; Row = "Decapitated heads"; Scene = "Town"; Test = {
            # A race keeps the models of its decapitation armor once an actor of it lost its head; the actor wears
            # the armor. The case swaps the head's files for the neck's and checks the race's copies change.
            param($run)
            $actor = Select-MRFActor $run "decapitation"
            if (-not $actor) { return New-MRFResult skip "no actor nearby" }
            Invoke-MRF -Command "kill $($actor.Id)" | Out-Null
            Start-Sleep -Seconds 2
            Invoke-MRF -Command "decapitate $($actor.Id)" | Out-Null
            Start-Sleep -Seconds 3
            $probe = "decapitation $($actor.Id)"
            $text = Get-MRFProbe $probe
            $models = @($text -split "`n" | ForEach-Object { if ($_ -match "^\s+model (\S.+\.nif)$") { $Matches[1] } })
            $head = $models | Where-Object { $_ -match "head" } | Select-Object -First 1
            $neck = $models | Where-Object { $_ -match "neck" } | Select-Object -First 1
            if (-not $head -or -not $neck -or $text -match "cache 0 null") {
                Invoke-MRF -Command "resurrect $($actor.Id)" | Out-Null
                return New-MRFResult skip "the race keeps no head and neck models: $text"
            }
            $paths = Get-MRFWeightPaths $head
            $sources = Get-MRFWeightPaths $neck
            $map = @{}
            for ($i = 0; $i -lt $paths.Count; $i++) { $map[$paths[$i]] = $sources[[math]::Min($i, $sources.Count - 1)] }
            $logStart = Get-MRFLogCount
            # An actor further off rebuilds its parts later than one nearby.
            $result = Test-MRFChange -Path $paths -Probe $probe -SourceMap $map -TimeoutSeconds 15
            Invoke-MRF -Command "resurrect $($actor.Id)" | Out-Null
            $handles = @((Get-MRFProbe $probe) -split "`n" | Where-Object { $_ -match "handles \d" }) -join "; "
            $retired = Get-MRFLogLines -After $logStart | Where-Object { $_ -match "decapitated.*what the reload does not reach" }
            if ($result.Status -eq "pass" -and ($retired -or $handles -match "retired [1-9]")) {
                $result = New-MRFResult fail "the race's preload kept the old files: $handles"
            }
            $result.Detail = "$($actor.Name) $($paths -join ', '): $($result.Detail); $handles"
            $result
        }
    }
    @{ Name = "skeever-mange"; Row = "Not in the table: the skeever mange"; Scene = "Town"; Test = {
            $skeever = Get-MRFForms -Type "NPC_" -Filter "skeever" | Where-Object { $_.Name -eq "Skeever" } | Select-Object -First 1
            if (-not $skeever) { return New-MRFResult skip "no skeever form" }
            Invoke-MRF -Command @("console player.placeatme $($skeever.Id)", "console tcai") | Out-Null
            Start-Sleep -Seconds 4
            $ref = Get-MRFActors 1500 | Where-Object { $_.Npc -eq $skeever.Id } | Select-Object -First 1
            # The mange is skinned and hard-coded (Creatures\Rat\mange.NIF): the case checks that the framework knows
            # the model while a skeever shows it, so a reload reaches it.
            $mange = "meshes\creatures\rat\mange.nif"
            $result = if (-not $ref) { New-MRFResult skip "the skeever did not appear" }
            else {
                $held = Get-MRFProbe "held $mange"
                $known = (Get-MRFProbe "loaded mange") -match "creatures"
                if ($held -match "not loaded") { New-MRFResult skip "no skeever shows the mange: $held" }
                elseif ($known) { New-MRFResult pass "the framework reports $mange; $held" }
                else { New-MRFResult fail "the framework does not know $mange while it is shown: $held" }
            }
            $cleanup = @("console tcai") + @(if ($ref) { "console $($ref.Id).disable" })
            Invoke-MRF -Command $cleanup | Out-Null
            $result
        }
    }

    # ---- Effects and magic
    @{ Name = "light-spell"; Row = "Light spells"; Scene = "Town"; Test = {
            Invoke-MRF -Command "cast $($MRFForms.Candlelight)|00000014" | Out-Null
            Start-Sleep -Seconds 2
            $line = Get-MRFProbeLines "effects model art" | Where-Object { $_ -match "model art [0-9A-F]{8} (\S.+?\.nif) target 00000014" } | Select-Object -First 1
            if (-not $line) { return New-MRFResult fail "Candlelight shows no art" }
            $path = if ($line -match "model art [0-9A-F]{8} (\S.+?\.nif) ") { ConvertTo-MRFMeshPath $Matches[1] }
            Test-MRFSwap -Path $path -Probe "effects target 00000014" -Shows { param($text) $text -cmatch "IceMesh" }
        }
    }
    @{ Name = "art-effect"; Row = "Art effects on references"; Scene = "Town"; Test = {
            Invoke-MRF -Command "cast $($MRFForms.Healing)|00000014" | Out-Null
            Start-Sleep -Milliseconds 500
            $line = Get-MRFProbeLines "effects model art" | Where-Object { $_ -match "model art [0-9A-F]{8} (\S.+?\.nif) target" -and $_ -notmatch "lightspell" } | Select-Object -First 1
            if (-not $line) { return New-MRFResult skip "no art effect playing" }
            $path = if ($line -match "model art [0-9A-F]{8} (\S.+?\.nif) ") { ConvertTo-MRFMeshPath $Matches[1] }
            Invoke-MRF -Command @("cast $($MRFForms.Healing)|00000014") | Out-Null
            Test-MRFSwap -Path $path -Probe "effects model art" -Shows { param($text) $text -cmatch "IceMesh" } -TimeoutSeconds 3
        }
    }
    @{ Name = "shader-addons"; Row = "Shader effects"; Scene = "Town"; Test = {
            $shader = Get-MRFProbeLines "shaders" | Where-Object { $_ -match "^\s+[0-9A-F]{8} debris [0-9A-F]{8} \S+\.nif" } | Select-Object -First 1
            if (-not $shader) { return New-MRFResult skip "no effect shader with addon models" }
            $id = ($shader.Trim() -split " ")[0]
            $paths = @(($shader.Trim() -split " ") | Where-Object { $_ -match "\.nif$" } | ForEach-Object { ConvertTo-MRFMeshPath $_ } | Select-Object -Unique)
            Invoke-MRF -Command "console player.pms $id" | Out-Null
            Start-Sleep -Seconds 2
            if ((Get-MRFProbe "effects shader $id") -notmatch "addons [1-9]") {
                Invoke-MRF -Command "console player.sms $id" | Out-Null
                return New-MRFResult skip "shader $id shows no addon models"
            }
            $result = Test-MRFSwap -Path $paths -Probe "effects shader $id" -Shows { param($text) $text -cmatch "IceMesh" }
            Invoke-MRF -Command "console player.sms $id" | Out-Null
            $result
        }
    }
    @{ Name = "summon-portal"; Row = "Summon portals"; Scene = "Town"; Test = {
            Invoke-MRF -Command "cast $($MRFForms.ConjureFamiliar)|00000014" | Out-Null
            $found = Wait-MRFProbe -Probe "effects summon" -Until { param($text) $text -match "summon art [0-9A-F]{8} \S" } -TimeoutSeconds 3
            $line = @($found -split "`n") | Where-Object { $_ -match "summon art [0-9A-F]{8} \S" } | Select-Object -First 1
            if (-not $line) { return New-MRFResult skip "no summon portal playing" }
            $path = if ($line -match "summon art [0-9A-F]{8} (\S.+?\.nif) ") { ConvertTo-MRFMeshPath $Matches[1] }
            # A portal already playing keeps its 3D; one still cloning, and the next ones, get the new art.
            Invoke-MRFServe -Path $path | Out-Null
            $playing = [bool](Wait-MRFProbe -Probe "effects summon" -Until { param($text) $text -cmatch "IceMesh" } -TimeoutSeconds 2)
            Start-Sleep -Seconds 3
            Invoke-MRF -Command "cast $($MRFForms.ConjureFamiliar)|00000014" | Out-Null
            $next = Wait-MRFProbe -Probe "effects summon" -Until { param($text) $text -cmatch "IceMesh" } -TimeoutSeconds 3
            Invoke-MRFRestore -Path $path | Out-Null
            if (-not $playing) { return New-MRFResult fail "$path`: the playing portal kept the old mesh" }
            if (-not $next) { return New-MRFResult fail "$path`: the next portal showed the old mesh" }
            New-MRFResult pass "$path`: the playing portal and the next one showed the new mesh"
        }
    }
    @{ Name = "casting-art"; Row = "Casting art on readied hands"; Scene = "Town"; Test = {
            Invoke-MRF -Command @("console player.addspell $($MRFForms.Flames)", "equipspell $($MRFForms.Flames)|00000014|right") | Out-Null
            if (-not (Invoke-MRFHands $true)) { return New-MRFResult skip "readying hands needs the game in the foreground" }
            $art = Get-MRFProbeLines "casting 00000014" | ForEach-Object { if ($_ -match "art [0-9A-F]{8} (\S.+?\.nif) ") { ConvertTo-MRFMeshPath $Matches[1] } } | Select-Object -First 1
            if (-not $art) { [void](Invoke-MRFHands $false); return New-MRFResult fail "Flames shows no casting art" }
            $result = Test-MRFSwap -Path $art -Probe "casting 00000014" -Shows { param($text) $text -cmatch "IceMesh" }
            [void](Invoke-MRFHands $false)
            $result
        }
    }
    @{ Name = "spell-preload"; Row = "Models equipped spells preload"; Scene = "Town"; Test = {
            # An equipped spell preloads its models (projectile, art) while it stays equipped. The reload builds the
            # preload again, so the next load reads the new bytes and the preload does not pin the old model.
            Invoke-MRF -Command @("console player.addspell $($MRFForms.Firebolt)", "equipspell $($MRFForms.Firebolt)|00000014|right") | Out-Null
            Start-Sleep -Seconds 1
            $spell = Get-MRFProbe "form $($MRFForms.Firebolt)"
            $path = if ($spell -match "projectile [0-9A-F]{8} (\S.+?\.nif) ") { ConvertTo-MRFMeshPath $Matches[1] }
            if (-not $path) { return New-MRFResult skip "Firebolt has no projectile model" }
            $held = Get-MRFProbe "held $path"
            if ($held -match "not loaded|handles 0 ") { return New-MRFResult skip "nothing preloads $path`: $held" }
            $logStart = Get-MRFLogCount
            $result = Test-MRFSwap -Path $path -Probe "entry $path" -Shows { param($text) $text -match "'FrostBarrier01" }
            $retired = @(Get-MRFLogLines -After $logStart | Where-Object { $_ -match ([regex]::Escape($path) + ": what the reload does not reach") })
            if ($result.Status -eq "pass" -and $retired.Count) { return New-MRFResult fail "the preload kept the old model: $($retired[0])" }
            $result.Detail = "$path ($held): $($result.Detail)"
            $result
        }
    }
    @{ Name = "bound-weapon"; Row = "Bound weapons"; Scene = "Town"; Test = {
            Invoke-MRF -Command "cast $($MRFForms.BoundSword)|00000014" | Out-Null
            Start-Sleep -Seconds 3
            $part = Get-MRFPartPaths "ref 00000014" | Where-Object { $_ -match "bound" } | Select-Object -First 1
            if (-not $part) { return New-MRFResult skip "the bound sword did not appear" }
            Test-MRFSwap -Path $part -Probe "find 00000014|icemesh"
        }
    }
    @{ Name = "projectile"; Row = "Projectiles"; Scene = "Town"; Test = {
            $spell = Get-MRFProbe "form $($MRFForms.Firebolt)"
            $path = if ($spell -match "projectile [0-9A-F]{8} (\S.+?\.nif) ") { ConvertTo-MRFMeshPath $Matches[1] }
            if (-not $path) { return New-MRFResult skip "Firebolt has no projectile model" }
            Invoke-MRF -Command @("console sgtm 0.1", "cast $($MRFForms.Firebolt)|00000014") | Out-Null
            Invoke-MRFServe -Path $path | Out-Null
            Invoke-MRF -Command "cast $($MRFForms.Firebolt)|00000014" | Out-Null
            $after = Wait-MRFProbe -Probe "find all|icemesh" -Until { param($text) $text -match "count [1-9]" } -TimeoutSeconds 3
            Invoke-MRF -Command "console sgtm 1" | Out-Null
            Invoke-MRFRestore -Path $path | Out-Null
            if (-not $after) { return New-MRFResult fail "$path`: the next projectile showed the old mesh" }
            New-MRFResult pass "$path`: the next projectile showed the new mesh"
        }
    }
    @{ Name = "projectile-in-flight"; Row = "Projectiles"; Scene = "Town"; Test = {
            # A projectile already flying shows the new mesh, without a second launch.
            $spell = Get-MRFProbe "form $($MRFForms.Firebolt)"
            $path = if ($spell -match "projectile [0-9A-F]{8} (\S.+?\.nif) ") { ConvertTo-MRFMeshPath $Matches[1] }
            if (-not $path) { return New-MRFResult skip "Firebolt has no projectile model" }
            $target = Find-MRFReference -Filter "STAT" -Exclude "marker|fx|water" -Radius 3000 -First 20 | Select-Object -Last 1
            if (-not $target) { return New-MRFResult skip "no static to aim at" }
            Invoke-MRF -Command @("console sgtm 0.02", "cast $($MRFForms.Firebolt)|$($target.Id)") | Out-Null
            Start-Sleep -Milliseconds 300
            Invoke-MRFServe -Path $path | Out-Null
            $flying = Wait-MRFProbe -Probe "find all|icemesh" -Until { param($text) $text -match "count [1-9]" } -TimeoutSeconds 2
            Invoke-MRF -Command "console sgtm 1" | Out-Null
            Start-Sleep -Seconds 2
            Invoke-MRFRestore -Path $path | Out-Null
            if (-not $flying) { return New-MRFResult fail "$path`: the projectile in flight kept the old mesh" }
            New-MRFResult pass "$path`: the projectile in flight showed the new mesh"
        }
    }
    @{ Name = "impact-playing"; Row = "Impact effects"; Scene = "Town"; Test = {
            # A playing impact particle shows the new mesh: one placed at the player as an impact places it.
            $path = "meshes\effects\impacteffects\impactarrowdust01.nif"
            Invoke-MRF -Command "spawnparticle $path|20" | Out-Null
            $found = Wait-MRFProbe -Probe "particles" -Until { param($text) $text -match "particle 0x" } -TimeoutSeconds 3
            if (-not $found) { return New-MRFResult skip "no particle playing" }
            Invoke-MRFServe -Path $path | Out-Null
            $playing = Wait-MRFProbe -Probe "particles icemesh" -Until { param($text) $text -match "named [1-9]" } -TimeoutSeconds 3
            Invoke-MRFRestore -Path $path | Out-Null
            if (-not $playing) { return New-MRFResult fail "$path`: the playing particle kept the old mesh: $(Get-MRFProbe 'particles icemesh')" }
            New-MRFResult pass "$path`: the playing particle showed the new mesh"
        }
    }
    @{ Name = "arrow-in-actor"; Row = "Arrows stuck in actors"; Scene = "Town"; Test = {
            param($run)
            $actor = Select-MRFActor $run "arrow-in-actor"
            if (-not $actor) { return New-MRFResult skip "no actor nearby" }
            $arrow = Get-MRFForms -Type "PROJ" -Filter "ironarrowflight" | Select-Object -First 1
            if (-not $arrow) { return New-MRFResult skip "no iron arrow projectile" }
            $stuck = Invoke-MRF -Command "attacharrow $($actor.Id)|$($arrow.Id)"
            if ($stuck -notmatch "arrow [0-9A-F]{8}") { return New-MRFResult skip "no arrow stuck: $stuck" }
            Test-MRFSwap -Path $arrow.Path -Probe "arrows $($actor.Id)|icemesh" -Shows { param($text) $text -match "named [1-9]" }
        }
    }
    @{ Name = "debris"; Row = "Debris"; Scene = "Town"; Test = {
            # A debris piece already falling shows the new mesh, where the old one was.
            $source = Get-MRFForms -Type "MISC" -Filter "clutter\common" | Where-Object { $_.Path -match "\.nif$" } | Select-Object -First 1
            if (-not $source) { return New-MRFResult skip "no clutter model with a body" }
            $spawned = Invoke-MRF -Command "spawndebris $($source.Path)|30"
            $found = Wait-MRFProbe -Probe "debris" -Until { param($text) $text -match "killed False" } -TimeoutSeconds 3
            if (-not $found) { return New-MRFResult skip "no debris playing: $spawned" }
            Invoke-MRFServe -Path $source.Path | Out-Null
            $playing = Wait-MRFProbe -Probe "debris icemesh" -Until { param($text) $text -match "killed False age \S+ named [1-9]" } -TimeoutSeconds 3
            Invoke-MRFRestore -Path $source.Path | Out-Null
            if (-not $playing) { return New-MRFResult fail "$($source.Path): the debris kept the old mesh: $(Get-MRFProbe 'debris icemesh')" }
            New-MRFResult pass "$($source.Path): the debris showed the new mesh"
        }
    }
    @{ Name = "weapon-blood"; Row = "Decals on objects and blood on weapons"; Scene = "Town"; Test = {
            # Blood on the player's weapon stays on it when the weapon's mesh reloads.
            $part = Get-MRFEquippedPart -Item $MRFForms.IronSword -Filter "\\weapons\\iron\\"
            if (-not $part) { return New-MRFResult fail "the iron sword shows no part" }
            $blood = Invoke-MRF -Command "weaponblood 00000014|0.8"
            if ($blood -notmatch "blood 3rd slot (\d+) alpha 0\.80") { return New-MRFResult skip "no blood on the weapon: $blood" }
            Test-MRFSwap -Path $part -Probe "weaponblood 00000014" -Shows { param($text) $text -match "blood 3rd slot \d+ alpha 0\.80 .* part (?!-)" -and (Get-MRFProbe "find 00000014|icemesh") -match "3rd [1-9]" }
        }
    }
    @{ Name = "decal"; Row = "Decals on objects and blood on weapons"; Scene = "Town"; Test = {
            # A decal on a static moves to its new mesh: put on the new 3D as a game load puts a saved one.
            # A static that real impacts left decals on; Firebolt scorches a few statics near the player if none has one.
            $findOwner = {
                Get-MRFProbeLines "decalowners" | ForEach-Object {
                    if ($_ -match "owner ([0-9A-F]{8}) decals \d+ STAT (\S.+\.nif)$") { [pscustomobject]@{ Id = $Matches[1]; Path = ConvertTo-MRFMeshPath $Matches[2] } }
                } | Select-Object -First 1
            }
            $subject = & $findOwner
            if (-not $subject) {
                $statics = Find-MRFReference -Filter "STAT" -Exclude "marker|fx|water|lod" -Radius 2000 -First 40 | Select-Object -First 6
                foreach ($candidate in $statics) {
                    Invoke-MRF -Command "cast $($MRFForms.Firebolt)|$($candidate.Id)" | Out-Null
                    Start-Sleep -Milliseconds 1500
                    $subject = & $findOwner
                    if ($subject) { break }
                }
            }
            if (-not $subject) { return New-MRFResult skip "no static has a decal: $((Get-MRFProbeLines 'decalowners') -join '; ')" }
            # The same bytes again, so the decal reaches the same faces of the new 3D.
            $before = Get-MRFProbe "decals $($subject.Id)"
            $oldRoot = if ($before -match "root (\S+)") { $Matches[1] }
            Invoke-MRF -Command "mesh $($subject.Path)" | Out-Null
            $after = Wait-MRFProbe -Probe "decals $($subject.Id)" -Until { param($text) $text -match "root (\S+)" -and $Matches[1] -ne $oldRoot -and $text -match "on [1-9]" } -TimeoutSeconds 4
            $after = if ($after) { $after } else { Get-MRFProbe "decals $($subject.Id)" }
            if ($after -match "root (\S+)" -and $Matches[1] -eq $oldRoot) { return New-MRFResult fail "$($subject.Path): the static did not reload: $after" }
            if ($after -notmatch "on [1-9]") { return New-MRFResult fail "$($subject.Path): the decal went away with the old 3D: before $before, after $after" }
            New-MRFResult pass "$($subject.Path): the decal is on the new 3D (before $before, after $after)"
        }
    }
    @{ Name = "actor-blood"; Row = "Blood on actors' armor and skin"; Scene = "Town"; Test = {
            param($run)
            # Blood on an actor is a skinned decal on the shapes it hit, kept relative to the pose it was hit in. A
            # rebuilt part goes without it, as at an equipment change: the case checks the part reloads with blood on
            # the actor and reports what is left of the blood.
            # Real blood: arrows shot into the actor, dead so that it starts no fight. Not every outfit takes blood where
            # the arrows land, so up to three actors are tried.
            $actor = $null
            $before = $null
            $tried = @()
            foreach ($attempt in 1..3) {
                $candidate = Select-MRFActor $run "actor-blood"
                if (-not $candidate) { break }
                Invoke-MRF -Command "kill $($candidate.Id)" | Out-Null
                Start-Sleep -Seconds 3
                foreach ($bone in "NPC Spine2 [Spn2]", "NPC Pelvis [Pelv]", "NPC L Thigh [LThg]", "NPC R UpperArm [RUar]", "NPC Head [Head]") {
                    Invoke-MRF -Command "bloodhit $($candidate.Id)|$($MRFForms.IronArrow)|$($MRFForms.HuntingBow)|$bone" | Out-Null
                    Start-Sleep -Milliseconds 300
                }
                $before = Wait-MRFProbe -Probe "skindecals $($candidate.Id)" -Until { param($text) $text -match "skindecals [1-9]" } -TimeoutSeconds 3
                if ($before) { $actor = $candidate; break }
                $tried += "$($candidate.Name): $(Get-MRFProbe "skindecals $($candidate.Id)")"
                Invoke-MRF -Command "resurrect $($candidate.Id)" | Out-Null
            }
            if (-not $actor) { return New-MRFResult skip "no blood stayed on an actor: $($tried -join '; ')" }
            # The torso, where the arrows hit, swapped for another armor's model of the kind, as npc-armor swaps one.
            $parts = @(Get-MRFPartPaths "ref $($actor.Id)" | Where-Object { $_ -match "\\(armor|clothes)\\" })
            $part = @($parts | Where-Object { $_ -match "cuirass|body|outfit|robes|torso" }) + $parts | Select-Object -First 1
            $map = if ($part) { Get-MRFArmorSource $part }
            if (-not $map) { Invoke-MRF -Command "resurrect $($actor.Id)" | Out-Null; return New-MRFResult skip "no other armor model like $part" }
            $shown = ConvertTo-MRFContent (Get-MRFProbe "ref $($actor.Id)")
            Invoke-MRFServe -Path @($map.Keys) -SourceMap $map | Out-Null
            $reloaded = Wait-MRFProbe -Probe "ref $($actor.Id)" -Until { param($text) (ConvertTo-MRFContent $text) -ne $shown } -TimeoutSeconds 8
            $after = Get-MRFProbe "skindecals $($actor.Id)"
            Invoke-MRFRestore -Path @($map.Keys) | Out-Null
            Invoke-MRF -Command "resurrect $($actor.Id)" | Out-Null
            if (-not $reloaded) { return New-MRFResult fail "$part did not reload with blood on the actor" }
            New-MRFResult pass "$part reloaded; blood before: $before; after: $after"
        }
    }
    @{ Name = "arrow-stuck"; Row = "Arrows stuck in the world"; Scene = "Town"; Test = {
            # An arrow projectile placed at the player flies off and sticks; the next one is placed after the reload.
            $arrow = Get-MRFForms -Type "PROJ" -Filter "ironarrowflight" | Select-Object -First 1
            if (-not $arrow) { return New-MRFResult skip "no iron arrow projectile" }
            Invoke-MRF -Command "console player.placeatme $($arrow.Id)" | Out-Null
            Start-Sleep -Seconds 3
            $stuck = Find-MRFReference -Filter "ironarrowflight" -Radius 6000 -First 5 | Select-Object -First 1
            if (-not $stuck) { return New-MRFResult skip "the arrow did not stay" }
            Invoke-MRFServe -Path $arrow.Path | Out-Null
            $old = Wait-MRFProbe -Probe "find $($stuck.Id)|icemesh" -Until { param($text) $text -match "3rd [1-9]" } -TimeoutSeconds 3
            Invoke-MRF -Command "console player.placeatme $($arrow.Id)" | Out-Null
            $next = Wait-MRFProbe -Probe "find all|icemesh" -Until { param($text) $text -match "count [1-9]" } -TimeoutSeconds 4
            Invoke-MRFRestore -Path $arrow.Path | Out-Null
            if (-not $old) { return New-MRFResult fail "$($arrow.Path): the stuck arrow kept the old mesh" }
            if (-not $next) { return New-MRFResult fail "$($arrow.Path): the next arrow showed the old mesh" }
            New-MRFResult pass "$($arrow.Path): the stuck arrow and the next one showed the new mesh"
        }
    }
    @{ Name = "on-demand-models"; Row = "Models the engine loads when it needs them"; Scene = "Town"; Test = {
            # Models the engine and its menus load when they need them: the next load reads the new bytes.
            $paths = @("meshes\clutter\books\book01\character assets\book01.nif", "meshes\interface\logo\logo.nif",
                "meshes\interface\intmenufogparticles.nif", "meshes\effects\explosionsplash.nif",
                "meshes\effects\dragoncrash\fxdragoncrashfurrow01.nif")
            $screen = Get-MRFForms -Type "STAT" -Filter "loadscreen" | Select-Object -First 1
            if ($screen) { $paths += $screen.Path }
            $results = foreach ($path in $paths) {
                if ((Get-MRFProbe "entry $path") -match "demand failed") { "$path missing"; continue }
                $result = Test-MRFSwap -Path $path -Probe "entry $path" -Shows { param($text) $text -match "'FrostBarrier01" }
                "$path $($result.Status)"
            }
            $status = if ($results -match " fail$") { "fail" } else { "pass" }
            New-MRFResult $status ($results -join "; ")
        }
    }
    @{ Name = "camera-shake"; Row = "Camera shake"; Scene = "Town"; Test = {
            # The player camera loads the shake once and keeps it. The shake's update reads the model's controller, so
            # the case loads the same bytes again rather than other ones, and checks the camera holds the database's
            # live entry and a new model afterwards.
            $path = "meshes\actors\character\camerashake.nif"
            $pattern = "model (0x[0-9a-f]+) handle live"
            $before = Get-MRFProbe "camerashake"
            if ($before -notmatch $pattern) { return New-MRFResult skip "no camera shake loaded: $before" }
            $old = $Matches[1]
            Invoke-MRF -Command "mesh $path" | Out-Null
            $after = Wait-MRFProbe -Probe "camerashake" -Until { param($text) $text -match $pattern -and $Matches[1] -ne $old }
            if (-not $after) { return New-MRFResult fail "the camera kept its model: $(Get-MRFProbe 'camerashake')" }
            Invoke-MRF -Command "shake 0.3|0.5" | Out-Null
            Start-Sleep -Seconds 1
            if ((Get-MRFProbe "camerashake") -notmatch "handle live") { return New-MRFResult fail "the shake lost its model after shaking" }
            New-MRFResult pass "$path loaded again"
        }
    }
    @{ Name = "muzzle-flash"; Row = "Projectile muzzle flashes"; Scene = "Town"; Test = {
            $line = Get-MRFProbeLines "muzzleflashes" | Where-Object { $_ -match "spell [0-9A-F]{8} .* type 0 " } | Select-Object -First 1
            if (-not $line) { return New-MRFResult skip "no spell fires a projectile with a muzzle flash" }
            $spell = if ($line -match "spell ([0-9A-F]{8})") { $Matches[1] }
            $flash = if ($line -match "muzzle (\S.+\.nif)$") { ConvertTo-MRFMeshPath $Matches[1] }
            # The live projectile holds the flash's entry for its life: the entry has to hold the new model right after the
            # reload, which the next launch clones (the flash itself shows only for an instant).
            Invoke-MRF -Command @("console sgtm 0.1", "cast $spell|00000014") | Out-Null
            Start-Sleep -Milliseconds 300
            $before = Get-MRFProbe "held $flash"
            Invoke-MRFServe -Path $flash | Out-Null
            $entry = Get-MRFProbe "entry $flash"
            Invoke-MRF -Command @("console sgtm 1") | Out-Null
            Start-Sleep -Seconds 2
            Invoke-MRFRestore -Path $flash | Out-Null
            if ($before -match "not loaded") { return New-MRFResult skip "the projectile loaded no muzzle flash: $before" }
            if ($entry -notmatch "'FrostBarrier01") { return New-MRFResult fail "$flash`: the database kept the old model while the projectile lived: $entry" }
            New-MRFResult pass "$flash`: while the projectile lived ($before), the database took the new model"
        }
    }
    @{ Name = "explosion"; Row = "Explosions"; Scene = "Town"; Test = {
            $form = Get-MRFProbe "form $($MRFForms.Explosion)"
            $path = if ($form -match "model (\S.+\.nif)") { ConvertTo-MRFMeshPath $Matches[1] }
            Invoke-MRF -Command @("console sgtm 0.05", "console player.placeatme $($MRFForms.Explosion)") | Out-Null
            Start-Sleep -Milliseconds 500
            Invoke-MRFServe -Path $path | Out-Null
            $playing = Wait-MRFProbe -Probe "find all|icemesh" -Until { param($text) $text -match "count [1-9]" } -TimeoutSeconds 2
            Invoke-MRF -Command "console sgtm 1" | Out-Null
            Start-Sleep -Seconds 4
            Invoke-MRF -Command @("console sgtm 0.05", "console player.placeatme $($MRFForms.Explosion)") | Out-Null
            $after = Wait-MRFProbe -Probe "find all|icemesh" -Until { param($text) $text -match "count [1-9]" } -TimeoutSeconds 3
            Invoke-MRF -Command "console sgtm 1" | Out-Null
            Start-Sleep -Seconds 3
            Invoke-MRFRestore -Path $path | Out-Null
            if (-not $playing) { return New-MRFResult fail "$path`: the playing explosion kept the old mesh" }
            if (-not $after) { return New-MRFResult fail "$path`: the next explosion showed the old mesh" }
            New-MRFResult pass "$path`: the playing explosion and the next one showed the new mesh"
        }
    }
    @{ Name = "impact-effect"; Row = "Impact effects"; Scene = "Town"; Test = {
            # Impact data sets that actors and forms preload hold their impact models for as long as they stay loaded.
            $path = "meshes\effects\impacteffects\impactarrowdust01.nif"
            if ((Get-MRFProbe "held $path") -match "not loaded") { return New-MRFResult skip "$path is not loaded" }
            # The next load of the path, as the next impact or lock demands it.
            $result = Test-MRFSwap -Path $path -Probe "entry $path" -Shows { param($text) $text -match "'FrostBarrier01" }
            if ($result.Status -eq "fail") { $result.Detail += "; " + (Get-MRFProbe "held $path") }
            $result
        }
    }
    @{ Name = "worn-enchantment"; Row = "(audit)"; Scene = "Town"; Test = {
            $weapon = Get-MRFForms -Type "WEAP" -Filter "of embers" | Select-Object -First 1
            if (-not $weapon) { return New-MRFResult skip "no enchanted weapon form" }
            [void](Get-MRFEquippedPart -Item $weapon.Id -Filter "weapons")
            Start-Sleep -Seconds 2
            New-MRFResult info ((Get-MRFProbeLines "audit") -join "`n")
        }
    }

    # ---- Menus
    @{ Name = "menu-deferral"; Row = "A menu's 3D item preview"; Scene = "Town"; Test = {
            $subject = Get-MRFSubject -Filter "MISC" -Place -PlaceFilter "lockpick"
            if (-not $subject) { return New-MRFResult skip "no clutter nearby" }
            Invoke-MRF -Command "menu open|InventoryMenu" | Out-Null
            Start-Sleep -Seconds 2
            Invoke-MRFServe -Path $subject.Path | Out-Null
            $inMenu = Wait-MRFProbe -Probe "find $($subject.Id)|icemesh" -Until { param($text) $text -match "3rd [1-9]" } -TimeoutSeconds 4
            $preview = Get-MRFProbe "preview"
            Invoke-MRF -Command "menu close|InventoryMenu" | Out-Null
            Start-Sleep -Seconds 1
            Invoke-MRFRestore -Path $subject.Path | Out-Null
            if (-not $inMenu) { return New-MRFResult fail "$($subject.Path) did not reload while the inventory was open" }
            New-MRFResult pass "$($subject.Path) reloaded with the inventory open; preview: $($preview -replace "`n", ";")"
        }
    }
    @{ Name = "menu-preview"; Row = "A menu's 3D item preview"; Scene = "Town"; Test = {
            # The inventory's preview of the selected item shows the new mesh with the menu still open.
            Invoke-MRF -Command @("console player.additem $($MRFForms.IronShield) 1") | Out-Null
            Invoke-MRF -Command "menu open|InventoryMenu" | Out-Null
            Start-Sleep -Seconds 2
            # A menu opened by a script has no item selected; the preview is set to show the shield, as a selection does.
            Invoke-MRF -Command "showpreview $($MRFForms.IronShield)" | Out-Null
            Start-Sleep -Seconds 1
            $preview = Get-MRFProbe "preview"
            $line = @($preview -split "`n" | Where-Object { $_ -match "^\s+item [0-9A-F]{8} model (\S.+?\.nif) 3D" }) | Select-Object -Last 1
            if (-not $line) { Invoke-MRF -Command "menu close|InventoryMenu" | Out-Null; return New-MRFResult skip "the inventory shows no item preview: $preview" }
            $path = if ($line -match "model (\S.+?\.nif) 3D") { ConvertTo-MRFMeshPath $Matches[1] }
            $result = Test-MRFSwap -Path $path -Probe "preview" -Shows { param($text) $text -cmatch "IceMesh" }
            Invoke-MRF -Command "menu close|InventoryMenu" | Out-Null
            $result.Detail = "$path`: $($result.Detail)"
            $result
        }
    }
    @{ Name = "menu-lockpicking"; Row = "Lockpicking models"; Scene = "Town"; Test = {
            # The lockpicking menu's models stay loaded all session; a reload has to replace what the next lock shows.
            $path = "meshes\interface\lockpicking\lockpick01.nif"
            if ((Get-MRFProbe "held $path") -match "not loaded") { return New-MRFResult skip "$path is not loaded" }
            # The next load of the path, as the next impact or lock demands it.
            $result = Test-MRFSwap -Path $path -Probe "entry $path" -Shows { param($text) $text -match "'FrostBarrier01" }
            if ($result.Status -eq "fail") { $result.Detail += "; " + (Get-MRFProbe "held $path") }
            $result
        }
    }
    @{ Name = "lockpick-preload"; Row = "Lockpicking models"; Scene = "Town"; Test = {
            # The first game load preloads the lockpicking models for the session, apart from the menu's own loads. A
            # reload loads the preload again, so it holds the database's live entry, not a retired one.
            $path = "meshes\interface\lockpicking\lockpickshiv01.nif"
            $pattern = [regex]::Escape($path) + " model (0x[0-9a-f]+) handle live"
            $before = Get-MRFProbe "lockpickpreload"
            if ($before -notmatch $pattern) { return New-MRFResult skip "the preload does not hold $path`: $before" }
            $old = $Matches[1]
            Invoke-MRF -Command "mesh $path" | Out-Null
            $after = Wait-MRFProbe -Probe "lockpickpreload" -Until { param($text) $text -match $pattern -and $Matches[1] -ne $old }
            if (-not $after) { return New-MRFResult fail "the preload kept its model: $(Get-MRFProbe 'lockpickpreload')" }
            New-MRFResult pass "$path preloaded again"
        }
    }
    @{ Name = "beast-form-preload"; Row = "Not in the table: beast-form preloads"; Scene = "Town"; Test = {
            # An actor that can change into a beast keeps the beast race's models preloaded.
            $power = Get-MRFForms -Type "SPEL" -Filter "beast form" | Select-Object -First 1
            if (-not $power) { return New-MRFResult skip "no beast form power" }
            Invoke-MRF -Command "console player.addspell $($power.Id)" | Out-Null
            Start-Sleep -Seconds 3
            $path = "meshes\actors\werewolfbeast\character assets\skeleton.nif"
            $held = Get-MRFProbe "held $path"
            if ($held -match "not loaded") { return New-MRFResult skip "the beast form preloads nothing here: $held" }
            Test-MRFSwap -Path $path -Probe "master $path" -Source "meshes\actors\character\character assets\skeletonbeast.nif" `
                -Shows { param($text) $text -match "'skeletonBeast" }
        }
    }
    @{ Name = "menu-skill-sky"; Row = "Models a menu loads while open"; Scene = "Town"; Test = {
            Invoke-MRF -Command "menu open|StatsMenu" | Out-Null
            Start-Sleep -Seconds 4
            $open = Get-MRFProbe "held meshes\interface\intperkskydome.nif"
            Invoke-MRF -Command "menu close|StatsMenu" | Out-Null
            Start-Sleep -Seconds 3
            $closed = Get-MRFProbe "held meshes\interface\intperkskydome.nif"
            if ($open -notmatch "handles [1-9]") { return New-MRFResult skip "the menu did not load the model: $open" }
            if ($closed -match "not loaded|handles 0 refs [01]$") { return New-MRFResult pass "let go of when the menu closes; open: $open" }
            New-MRFResult fail "still held after the menu closed: $closed"
        }
    }

    @{ Name = "particle-pool-watersplash"; Row = "Default water splash"; Scene = "Town"; Test = {
            # The pool fills its splash entry with the first splash.
            if ((Get-MRFProbe "poolpaths") -notmatch "watersplash") { return New-MRFResult skip "the pool holds no splash yet" }
            Test-MRFChange -Path "meshes\effects\watersplash.nif" -Probe "poolpaths" -Source (Get-MRFReplacement)
        }
    }
    @{ Name = "cell-buffer"; Row = "Not in the table: the cell buffer"; Scene = "Town"; Test = {
            # A reload keeps the cell buffer, as vanilla play does, unless a buffered cell shows the changed model.
            $before = Get-MRFProbe "buffer"
            if ($before -notmatch "(interior|exterior) [1-9]") { return New-MRFResult skip "the cell buffer is empty: $before" }
            $subject = Find-MRFReference -Filter "STAT" -Exclude "marker|fx|water" -First 20 | Select-Object -First 1
            if (-not $subject) { return New-MRFResult skip "no static nearby" }
            $logStart = Get-MRFLogCount
            Invoke-MRF -Command "mesh $($subject.Path)" | Out-Null
            Start-Sleep -Seconds 2
            $after = Get-MRFProbe "buffer"
            $emptied = Get-MRFLogLines -After $logStart | Where-Object { $_ -match "cell buffer is emptied" }
            if ($emptied) { return New-MRFResult info "a buffered cell showed $($subject.Path); emptied: $before -> $after" }
            if ($after -ne $before) { return New-MRFResult fail "the buffer changed: $before -> $after" }
            New-MRFResult pass "$before kept"
        }
    }
    # ---- Reports: held models nobody accounts for
    @{ Name = "audit-town"; Row = "(audit)"; Scene = "Town"; Test = { New-MRFResult info ((Get-MRFProbeLines "audit") -join "`n") } }

    # ---- The tundra
    @{ Name = "flora"; Row = "Placed objects"; Scene = "Tundra"; Test = { Test-MRFReference -Filter "FLOR" -Place } }
    @{ Name = "tree"; Row = "Placed objects"; Scene = "Tundra"; Test = { Test-MRFReference -Filter "TREE" -Place } }
    @{ Name = "tree-real"; Row = "Placed objects"; Scene = "Tundra"; Test = {
            # A tree with a trunk, branches and wind, not a plant made a tree record.
            $subject = Get-MRFSubject -Filter "landscape\trees" -Exclude "marker|fx|water|_far|\.bto$" -Place -PlaceType "TREE" -PlaceFilter "landscape\trees"
            if (-not $subject) { return New-MRFResult skip "no tree nearby" }
            $result = Test-MRFSwap -Path $subject.Path -Probe "find $($subject.Id)|icemesh"
            $result.Detail = "$($subject.Id) $($subject.Path): $($result.Detail)"
            $result
        }
    }
    @{ Name = "static-collection"; Row = "Not in the table: static collections"; Scene = "Tundra"; Test = { Test-MRFReference -Filter "SCOL" } }
    @{ Name = "grass"; Row = "Grass"; Scene = "Tundra"; Test = {
            $grass = @(Get-MRFProbeLines "grass" | ForEach-Object { if ($_ -match "^\s+cell [0-9A-F]{8} (\S+\.nif)") { ConvertTo-MRFMeshPath $Matches[1] } } | Select-Object -Unique)
            if ($grass.Count -lt 1) { return New-MRFResult skip "no grass here" }
            $source = Get-MRFSpareFormPath -Type "GRAS" -Filter "" -Not $grass[0]
            Test-MRFChange -Path $grass[0] -Probe "grass" -Source $source -TimeoutSeconds 10
        }
    }
    @{ Name = "lod-objects"; Row = "Object and terrain LOD blocks"; Scene = "Tundra"; Test = {
            $blocks = @(Get-MRFLodBlocks | Where-Object { $_.HasObjects })
            if ($blocks.Count -lt 2) { return New-MRFResult skip "fewer than two level 4 object LOD blocks loaded" }
            Test-MRFChange -Path $blocks[0].Objects -Probe $blocks[0].Probe -Source $blocks[1].Objects -Pointers -TimeoutSeconds 10
        }
    }
    @{ Name = "lod-terrain"; Row = "Object and terrain LOD blocks"; Scene = "Tundra"; Test = {
            $blocks = @(Get-MRFLodBlocks | Where-Object { $_.HasTerrain })
            if ($blocks.Count -lt 2) { return New-MRFResult skip "fewer than two level 4 terrain LOD blocks loaded" }
            Test-MRFChange -Path $blocks[0].Terrain -Probe $blocks[0].Probe -Source $blocks[1].Terrain -Pointers -TimeoutSeconds 10
        }
    }
    @{ Name = "lod-trees"; Row = "Tree LOD"; Scene = "Tundra"; Test = {
            $blocks = @(Get-MRFLodBlocks | Where-Object { $_.HasTrees })
            if ($blocks.Count -lt 2) { return New-MRFResult skip "fewer than two level 4 tree LOD blocks loaded" }
            Test-MRFChange -Path $blocks[0].Trees -Probe $blocks[0].Probe -Source $blocks[1].Trees -Pointers -TimeoutSeconds 10
        }
    }
    @{ Name = "audit-tundra"; Row = "(audit)"; Scene = "Tundra"; Test = { New-MRFResult info ((Get-MRFProbeLines "audit") -join "`n") } }

    # ---- The coast
    @{ Name = "generated-water"; Row = "Generated water"; Scene = "Coast"; Test = {
            if (-not (Get-MRFProbeLines "water" | Where-Object { $_ -match "temp=True" })) { return New-MRFResult skip "no generated water here" }
            # The generation makes new references, so the check looks for the source's shape on them.
            Test-MRFWater (Test-MRFSwap -Path "meshes\water\defaultproceduralwater.nif" -Probe "water" -Source "meshes\water\water2048.nif" `
                    -Shows { param($text) $text -match "temp=True.*\[Water2048" } -TimeoutSeconds 10)
        }
    }
    @{ Name = "material-static"; Row = "Statics with a directional material"; Scene = "Coast"; Test = {
            $row = Get-MRFProbeLines "material 8192" | Where-Object { $_ -match "scale 1\.00 " } | Select-Object -First 1
            if (-not $row) { return New-MRFResult skip "no unscaled static with a directional material here" }
            $id = ($row.Trim() -split " ")[0]
            $path = ConvertTo-MRFMeshPath (($row.Trim() -split " ", 9)[8])
            $result = Test-MRFSwap -Path $path -Probe "find $id|icemesh"
            $result.Detail = "$id $path`: $($result.Detail)"
            $result
        }
    }
    @{ Name = "material-static-scaled"; Row = "Statics with a directional material"; Scene = "Coast"; Test = {
            $row = Get-MRFProbeLines "material 8192" | Where-Object { $_ -match "scale \d\.\d\d " -and $_ -notmatch "scale 1\.00 " } | Select-Object -First 1
            if (-not $row) { return New-MRFResult skip "no scaled static with a directional material here" }
            $id = ($row.Trim() -split " ")[0]
            $path = ConvertTo-MRFMeshPath (($row.Trim() -split " ", 9)[8])
            $result = Test-MRFSwap -Path $path -Probe "find $id|icemesh"
            $result.Detail = "$id $path`: $($result.Detail)"
            $result
        }
    }
    @{ Name = "audit-coast"; Row = "(audit)"; Scene = "Coast"; Test = { New-MRFResult info ((Get-MRFProbeLines "audit") -join "`n") } }
)
