#requires -Version 5.1
<#
.NOTES
    Runs a real scrollbar drag against a corehostw window and captures:
      - process CPU cycles / thread CPU time
      - optional ETW CPU trace through Windows Performance Recorder (WPR)
      - real screenshots (before, during, top, after)
    The test process is per-monitor DPI aware. Window geometry, scrollbar
    coordinates and mouse input are all computed in physical pixels after
    querying GetDpiForWindow; the console row count is queried inside the
    child PowerShell so it also works on a different display scale/size.
#>
[CmdletBinding()]
param(
    [string]$Exe = "",
    [string]$OutputDirectory = "",
    [int]$Cycles = 3,
    [double]$IntervalMs = 1.0,
    [double]$SpeedDipPerSecond = 375.0,
    [double]$XFrequencyHz = 2.0,
    [double]$XAmplitudeDip = 2.0,
    [int]$Screens = 8,
    [double]$XInsetDip = 10.0,
    [string]$EtwProfile = "CPU.light",
    [switch]$NoEtw,
    [switch]$NoScreenshots,
    [switch]$Manual,
    [int]$ManualSeconds = 15,
    [int]$ReadyTimeoutSeconds = 45,
    [int]$DuringAfterSamples = 300
)

$ErrorActionPreference = "Stop"

if ([string]::IsNullOrWhiteSpace($Exe)) {
    $Exe = Join-Path $PSScriptRoot "corehostw.exe"
}
if (-not (Test-Path -LiteralPath $Exe -PathType Leaf)) {
    throw "corehostw binary not found: $Exe"
}
$Exe = (Resolve-Path -LiteralPath $Exe).Path

if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $OutputDirectory = Join-Path $PSScriptRoot ("results\" + (Get-Date -Format "yyyyMMdd-HHmmss"))
}
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
$OutputDirectory = (Resolve-Path -LiteralPath $OutputDirectory).Path

$helperSource = Join-Path $PSScriptRoot "CoreHostMeasureNative.cs"
if (-not (Test-Path -LiteralPath $helperSource)) {
    throw "CoreHostMeasureNative.cs not found next to Measure-Scroll.ps1"
}
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition (Get-Content -LiteralPath $helperSource -Raw) -ReferencedAssemblies "System.Drawing"

$dpiAwareness = [CoreHostMeasureNative]::EnableDpiAwareness()
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)

$contentScriptPath = Join-Path $OutputDirectory "corehost_scroll_content.ps1"
$metaPath = Join-Path $OutputDirectory "content_meta.json"
$initialPath = Join-Path $OutputDirectory "initial.png"
$duringPath = Join-Path $OutputDirectory "during.png"
$topPath = Join-Path $OutputDirectory "top.png"
$afterPath = Join-Path $OutputDirectory "after.png"
$etlPath = Join-Path $OutputDirectory ("corehost_scroll_" + (Get-Date -Format "HHmmss") + ".etl")
$summaryPath = Join-Path $OutputDirectory "summary.json"
$wprStartLog = Join-Path $OutputDirectory "wpr_start.log"
$wprStopLog = Join-Path $OutputDirectory "wpr_stop.log"

$contentScript = @'
param(
    [string]$MetaPath,
    [int]$Screens = 8
)
$rows = 0
try { $rows = [Console]::WindowHeight } catch { }
if ($rows -le 0) {
    try { $rows = $Host.UI.RawUI.WindowSize.Height } catch { $rows = 30 }
}
if ($rows -le 0) { $rows = 30 }
$columns = 0
try { $columns = [Console]::WindowWidth } catch { }
if ($columns -le 0) {
    try { $columns = $Host.UI.RawUI.WindowSize.Width } catch { $columns = 120 }
}
if ($columns -le 0) { $columns = 120 }
if ($Screens -lt 2) { $Screens = 2 }
$total = $rows * $Screens
$width = [Math]::Max(20, $columns - 1)
$pattern = 'abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ'
$builder = New-Object System.Text.StringBuilder
for ($i = 1; $i -le $total; $i++) {
    $prefix = ('line-{0:D4} ' -f $i)
    $length = [Math]::Max(1, $width - $prefix.Length)
    $body = $pattern
    while ($body.Length -lt $length) { $body += $pattern }
    [void]$builder.Append($prefix)
    [void]$builder.Append($body.Substring(0, [Math]::Min($length, $body.Length)))
    [void]$builder.AppendLine()
}
[Console]::Write($builder.ToString())
[Console]::Out.Flush()
Start-Sleep -Milliseconds 1000
$meta = @{
    rows = $rows
    columns = $columns
    lines = $total
    screens = $Screens
    generated = (Get-Date).ToString("o")
}
$meta | ConvertTo-Json | Set-Content -LiteralPath $MetaPath -Encoding UTF8
'@
Set-Content -LiteralPath $contentScriptPath -Value $contentScript -Encoding UTF8

$process = $null
$wprStarted = $false
$etwError = ""
$etwDropped = 0
$elapsedMs = 0
$mouseMoves = 0
$moveDurationMs = 0
$cyclesDelta = [uint64]0
$cpuBefore = 0.0
$cpuAfter = 0.0
$threadRows = @()
$logFile = $null
$logOffset = 0
$logSummary = $null
$screenshots = @{}
$clientWidth = 0
$clientHeight = 0
$originX = 0
$originY = 0
$dpi = 0
$rows = 0
$lines = 0
$scale = 1.0
$yBottom = 0
$yTop = 0

try {
    $launchTime = Get-Date
    $childArguments = @(
        "powershell.exe",
        "-NoProfile",
        "-NoExit",
        "-ExecutionPolicy",
        "Bypass",
        "-File",
        ('"' + $contentScriptPath + '"'),
        "-MetaPath",
        ('"' + $metaPath + '"'),
        "-Screens",
        [string]$Screens
    )
    # Use ProcessStartInfo instead of the Start-Process cmdlet: the cmdlet can
    # block in this automation environment when the GUI process spawns a
    # console child with inherited handles.
    $startInfo = New-Object System.Diagnostics.ProcessStartInfo
    $startInfo.FileName = $Exe
    $startInfo.Arguments = $childArguments -join ' '
    $startInfo.WorkingDirectory = Split-Path -Parent $Exe
    $startInfo.UseShellExecute = $false
    $process = [System.Diagnostics.Process]::Start($startInfo)
    if ($null -eq $process) { throw "failed to start corehostw" }

    $deadline = (Get-Date).AddSeconds($ReadyTimeoutSeconds)
    while (-not (Test-Path -LiteralPath $metaPath)) {
        if ($process.HasExited) { throw "corehostw exited before content was ready (exit code $($process.ExitCode))" }
        if ((Get-Date) -gt $deadline) { throw "timed out waiting for content metadata: $metaPath" }
        Start-Sleep -Milliseconds 100
    }
    $meta = Get-Content -LiteralPath $metaPath -Raw | ConvertFrom-Json
    $rows = [int]$meta.rows
    $lines = [int]$meta.lines
    if ($rows -le 0 -or $lines -le 0) { throw "invalid content metadata" }

    $hwnd = [IntPtr]::Zero
    while ($hwnd -eq [IntPtr]::Zero) {
        if ($process.HasExited) { throw "corehostw exited before window creation" }
        $process.Refresh()
        $hwnd = $process.MainWindowHandle
        if ($hwnd -eq [IntPtr]::Zero) {
            if ((Get-Date) -gt $deadline) { throw "timed out waiting for the corehostw window" }
            Start-Sleep -Milliseconds 100
        }
    }

    if (-not [CoreHostMeasureNative]::ForceForeground($hwnd)) {
        throw "could not bring the corehostw window to the foreground; close overlapping windows and rerun"
    }
    Start-Sleep -Milliseconds 500

    $rect = New-Object "CoreHostMeasureNative+RECT"
    if (-not [CoreHostMeasureNative]::GetClientRect($hwnd, [ref]$rect)) { throw "GetClientRect failed" }
    $origin = New-Object "CoreHostMeasureNative+POINT"
    $origin.x = 0
    $origin.y = 0
    if (-not [CoreHostMeasureNative]::ClientToScreen($hwnd, [ref]$origin)) { throw "ClientToScreen failed" }
    $clientWidth = $rect.right - $rect.left
    $clientHeight = $rect.bottom - $rect.top
    $originX = $origin.x
    $originY = $origin.y
    $dpi = [CoreHostMeasureNative]::GetDpiForWindow($hwnd)
    if ($dpi -le 0) { $dpi = 96 }
    $scale = [double]$dpi / 96.0
    $speedPxPerSecond = $SpeedDipPerSecond * $scale
    if ($clientWidth -le 0 -or $clientHeight -le 0) { throw "invalid client rect" }

    if (-not $NoScreenshots) {
        [CoreHostMeasureNative]::Capture($initialPath, $originX, $originY, $clientWidth, $clientHeight)
        $screenshots["initial"] = $initialPath
    }

    $barWidth = 16.0 * $scale
    $trackTop = $originY + 26.0 * $scale
    $trackHeight = $clientHeight - 52.0 * $scale
    if ($trackHeight -le 0.0) { throw "scrollbar track has no height" }
    $contentRows = [Math]::Max(1, $rows)
    $totalRows = [Math]::Max(1, $lines)
    $minThumb = [Math]::Min(24.0 * $scale, $trackHeight)
    $thumbHeight = [Math]::Min($trackHeight, [Math]::Max($minThumb, $trackHeight * $contentRows / $totalRows))
    $insetPixels = [Math]::Max($XInsetDip * $scale, $barWidth * 0.75)
    if ($insetPixels -gt ($barWidth - 1.0)) { $insetPixels = $barWidth - 1.0 }
    $xCenter = [int][Math]::Round($originX + $clientWidth - $insetPixels)
    $xMinAllowed = $originX + $clientWidth - $barWidth + 1.0
    $xMaxAllowed = $originX + $clientWidth - 1.0
    $xAmplitude = [Math]::Min($XAmplitudeDip * $scale,
        [Math]::Max(0.0, [Math]::Min($xCenter - $xMinAllowed, $xMaxAllowed - $xCenter)))
    $xAmplitudePx = [int][Math]::Max(0, [Math]::Round($xAmplitude))
    $yBottom = [int][Math]::Round($trackTop + ($trackHeight - $thumbHeight) + $thumbHeight / 2.0)
    $yTop = [int][Math]::Round($trackTop + $thumbHeight / 2.0)

    [CoreHostMeasureNative]::MoveMouseAbsolute($xCenter, $yBottom)
    Start-Sleep -Milliseconds 300

    # Locate an optional profile log before the measured drag.
    $logDir = Join-Path (Split-Path -Parent $Exe) "logs"
    if (Test-Path -LiteralPath $logDir) {
        $logArchive = @(Get-ChildItem -LiteralPath $logDir -Filter "corehost_*.log" -File -ErrorAction SilentlyContinue |
            Where-Object { $_.LastWriteTime -ge $launchTime.AddSeconds(-5) } |
            Sort-Object LastWriteTime -Descending)
        if ($logArchive.Count -gt 0) { $logFile = $logArchive[0].FullName }
        if ($null -ne $logFile) {
            try { $logOffset = (Get-Item -LiteralPath $logFile).Length } catch { $logOffset = 0 }
        }
    }

    $process.Refresh()
    $snapshotBefore = Get-Process -Id $process.Id
    $cyclesBefore = [CoreHostMeasureNative]::ProcessCycles($process.Id)
    $cpuBefore = [CoreHostMeasureNative]::ProcessCpuMs($process.Id)
    $threadsBefore = @{}
    foreach ($thread in $snapshotBefore.Threads) {
        $threadsBefore[[uint32]$thread.Id] = [CoreHostMeasureNative]::ThreadCpuMs([uint32]$thread.Id)
    }

    if (-not $NoEtw -and $isAdmin) {
        $wprCommand = Get-Command wpr.exe -ErrorAction SilentlyContinue
        if ($null -ne $wprCommand) {
            try {
                & $wprCommand.Source -start $EtwProfile -filemode *> $wprStartLog
                if ($LASTEXITCODE -eq 0) {
                    $wprStarted = $true
                    Start-Sleep -Milliseconds 1000
                } else {
                    $etwError = "wpr -start failed (exit $LASTEXITCODE); see $wprStartLog"
                }
            } catch {
                $etwError = "wpr -start failed: $($_.Exception.Message)"
            }
        } else {
            $etwError = "wpr.exe was not found; ETW capture skipped"
        }
    } elseif (-not $NoEtw -and -not $isAdmin) {
        $etwError = "not elevated: ETW capture skipped (run PowerShell as Administrator)"
    }

    if ($Manual)
    {
        $manualTotalMs = [Math]::Max(1, $ManualSeconds * 1000)
        $manualHalfMs = [Math]::Max(1, [int]($manualTotalMs / 2))
        Write-Host ""
        Write-Host ("MANUAL MODE: drag the corehost scrollbar now; recording for {0}s..." -f $ManualSeconds)
        Write-Host "The child shell is powershell.exe; the measurement window is already in the foreground."
        $manualWatch = [System.Diagnostics.Stopwatch]::StartNew()
        Start-Sleep -Milliseconds $manualHalfMs
        if (-not $NoScreenshots) {
            [CoreHostMeasureNative]::Capture($duringPath, $originX, $originY, $clientWidth, $clientHeight)
            if (Test-Path -LiteralPath $duringPath) { $screenshots["during"] = $duringPath }
        }
        $manualRemainingMs = [Math]::Max(0, $manualTotalMs - $manualWatch.ElapsedMilliseconds)
        if ($manualRemainingMs -gt 0) { Start-Sleep -Milliseconds $manualRemainingMs }
        if (-not $NoScreenshots) {
            [CoreHostMeasureNative]::Capture($afterPath, $originX, $originY, $clientWidth, $clientHeight)
            if (Test-Path -LiteralPath $afterPath) { $screenshots["after"] = $afterPath }
        }
        $elapsedMs = $manualWatch.ElapsedMilliseconds
        $mouseMoves = 0
        $moveDurationMs = 0
    }
    else
    {
        $elapsedMs = [CoreHostMeasureNative]::Drag($xCenter, $xAmplitudePx, $yBottom, $yTop, $Cycles, $IntervalMs,
            $speedPxPerSecond, $XFrequencyHz)
        $mouseMoves = [CoreHostMeasureNative]::LastMouseMoves
        $moveDurationMs = [CoreHostMeasureNative]::LastMoveDurationMs
    }

    $process.Refresh()
    $snapshotAfter = Get-Process -Id $process.Id
    $cyclesAfter = [CoreHostMeasureNative]::ProcessCycles($process.Id)
    $cpuAfter = [CoreHostMeasureNative]::ProcessCpuMs($process.Id)
    if ($cyclesAfter -ge $cyclesBefore) { $cyclesDelta = $cyclesAfter - $cyclesBefore }

    $threadsAfter = @{}
    foreach ($thread in $snapshotAfter.Threads) {
        $threadsAfter[[uint32]$thread.Id] = [CoreHostMeasureNative]::ThreadCpuMs([uint32]$thread.Id)
    }
    $threadRows = @()
    foreach ($threadId in $threadsAfter.Keys) {
        if (-not $threadsBefore.ContainsKey($threadId)) { continue }
        $before = $threadsBefore[$threadId]
        $after = $threadsAfter[$threadId]
        if ($before -lt 0 -or $after -lt 0) { continue }
        if ($after -gt $before) {
            $threadRows += [pscustomobject]@{
                thread_id = $threadId
                cpu_ms = [Math]::Round(($after - $before), 1)
                name = [CoreHostMeasureNative]::ThreadName($threadId)
            }
        }
    }
    $threadRows = @($threadRows | Sort-Object cpu_ms -Descending)

    if ($wprStarted) {
        try {
            & (Get-Command wpr.exe).Source -stop $etlPath *> $wprStopLog
            if ($LASTEXITCODE -ne 0) {
                $etwError = "wpr -stop failed (exit $LASTEXITCODE); see $wprStopLog"
            }
        } catch {
            $etwError = "wpr -stop failed: $($_.Exception.Message)"
        }
        $wprStarted = $false
        if (Test-Path -LiteralPath $wprStopLog) {
            $stopText = Get-Content -LiteralPath $wprStopLog -Raw -ErrorAction SilentlyContinue
            $dropMatch = [regex]::Match($stopText, 'dropped\s+(\d+)\s+events', 'IgnoreCase')
            if ($dropMatch.Success) {
                $etwDropped = [int]$dropMatch.Groups[1].Value
                if ($etwDropped -gt 0 -and [string]::IsNullOrEmpty($etwError)) {
                    $etwError = "WPR reported dropped events; use a lighter profile or increase buffers"
                }
            }
        }
    }

    if (-not $Manual -and -not $NoScreenshots) {
        $legSamples = [Math]::Max(1, [int][Math]::Floor(
            (($yBottom - $yTop) / $speedPxPerSecond) * 1000.0 / $IntervalMs))
        $duringSamples = [Math]::Max(1, [Math]::Min($DuringAfterSamples, [Math]::Max(1, [int]($legSamples / 2))))
        [void][CoreHostMeasureNative]::DragWithShots(
            $xCenter, $xAmplitudePx, $yBottom, $yTop, $Cycles, $IntervalMs, $speedPxPerSecond, $XFrequencyHz,
            $duringSamples, $duringPath, $topPath, $afterPath,
            $originX, $originY, $clientWidth, $clientHeight)
        if (Test-Path -LiteralPath $duringPath) { $screenshots["during"] = $duringPath }
        if (Test-Path -LiteralPath $topPath) { $screenshots["top"] = $topPath }
        if (Test-Path -LiteralPath $afterPath) { $screenshots["after"] = $afterPath }
    }

    if ($null -ne $logFile) {
        try {
            $logStream = [System.IO.File]::Open($logFile, [System.IO.FileMode]::Open,
                [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
            try {
                if ($logOffset -gt $logStream.Length) { $logOffset = 0 }
                [void]$logStream.Seek($logOffset, [System.IO.SeekOrigin]::Begin)
                $logReader = New-Object System.IO.StreamReader($logStream, [System.Text.Encoding]::UTF8)
                $logText = $logReader.ReadToEnd()
                $logReader.Dispose()
            } finally {
                $logStream.Dispose()
            }
            $presentMatches = [regex]::Matches($logText, '(?m)^\[[^\]]+\]\s+\S+\s+present_frame\s+total=([0-9.]+)')
            $present = @()
            foreach ($match in $presentMatches) { $present += [double]$match.Groups[1].Value }
            $presentSorted = @($present | Sort-Object)
            $p95 = 0.0
            if ($presentSorted.Count -gt 0) {
                $p95 = $presentSorted[[Math]::Min($presentSorted.Count - 1, [int][Math]::Floor($presentSorted.Count * 0.95))]
            }
            $contentMatches = [regex]::Matches($logText, '(?m)^\[[^\]]+\]\s+render_content\s+.*?total=([0-9.]+)')
            $content = @()
            foreach ($match in $contentMatches) { $content += [double]$match.Groups[1].Value }
            $contentSorted = @($content | Sort-Object)
            $contentP95 = 0.0
            if ($contentSorted.Count -gt 0) {
                $contentP95 = $contentSorted[[Math]::Min($contentSorted.Count - 1, [int][Math]::Floor($contentSorted.Count * 0.95))]
            }
            $presentMax = 0.0
            $presentP95 = 0.0
            $contentMax = 0.0
            if ($presentSorted.Count -gt 0) {
                $presentMax = $presentSorted[-1]
                $presentP95 = $p95
            }
            if ($contentSorted.Count -gt 0) {
                $contentMax = $contentSorted[-1]
            }
            $logSummary = [pscustomobject]@{
                path = $logFile
                present_frame_count = $present.Count
                present_frame_max_ms = $presentMax
                present_frame_p95_ms = $presentP95
                content_render_count = $content.Count
                content_render_max_ms = $contentMax
                content_render_p95_ms = $contentP95
            }
        } catch {
            $logSummary = [pscustomobject]@{ path = $logFile; error = $_.Exception.Message }
        }
    }

    $summary = [pscustomobject]@{
        timestamp = (Get-Date).ToString("o")
        computer = $env:COMPUTERNAME
        user = $env:USERNAME
        os = [System.Environment]::OSVersion.VersionString
        powershell = $PSVersionTable.PSVersion.ToString()
        exe = $Exe
        exe_version = (Get-Item -LiteralPath $Exe).VersionInfo.FileVersion
        binary_has_pdb = Test-Path -LiteralPath ([System.IO.Path]::ChangeExtension($Exe, ".pdb"))
        window = [pscustomobject]@{
            client_width_px = $clientWidth
            client_height_px = $clientHeight
            origin_x_px = $originX
            origin_y_px = $originY
            dpi = $dpi
            dpi_scale = $scale
            dpi_awareness = $dpiAwareness
        }
        content = [pscustomobject]@{
            visible_rows = $rows
            generated_lines = $lines
            screens = $Screens
            scrollbar_x_center_px = $xCenter
            scrollbar_x_amplitude_px = $xAmplitudePx
            scrollbar_y_bottom_px = $yBottom
            scrollbar_y_top_px = $yTop
            scrollbar_bar_width_px = $barWidth
            scrollbar_thumb_height_px = $thumbHeight
        }
        drag = [pscustomobject]@{
            mode = if ($Manual) { "manual" } else { "automatic" }
            manual_seconds = if ($Manual) { $ManualSeconds } else { 0 }
            cycles = $Cycles
            interval_ms = $IntervalMs
            requested_sample_hz = 1000.0 / $IntervalMs
            speed_dip_per_second = $SpeedDipPerSecond
            speed_px_per_second = $speedPxPerSecond
            x_frequency_hz = $XFrequencyHz
            x_amplitude_dip = $XAmplitudeDip
            mouse_moves = $mouseMoves
            move_duration_ms = $moveDurationMs
            actual_move_hz = if ($moveDurationMs -gt 0) { 1000.0 * $mouseMoves / $moveDurationMs } else { 0.0 }
            elapsed_ms = $elapsedMs
            process_cpu_ms = [Math]::Round(($cpuAfter - $cpuBefore), 1)
            process_cycles = $cyclesDelta
            cycles_per_cycle = if (-not $Manual -and $Cycles -gt 0) { [double]$cyclesDelta / $Cycles } else { 0.0 }
            threads = $threadRows
        }
        etw = [pscustomobject]@{
            enabled = ($null -ne $etlPath -and (Test-Path -LiteralPath $etlPath))
            profile = $EtwProfile
            etl_path = $etlPath
            dropped_events = $etwDropped
            start_log = $wprStartLog
            stop_log = $wprStopLog
            error = $etwError
        }
        logs = $logSummary
        screenshots = $screenshots
    }

    $summary | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $summaryPath -Encoding UTF8

    Write-Host ""
    Write-Host "corehost scroll measurement"
    Write-Host ("  exe        : {0}" -f $Exe)
    Write-Host ("  window     : {0}x{1} px, dpi={2}, scale={3:N2}" -f $clientWidth, $clientHeight, $dpi, $scale)
    Write-Host ("  rows/lines : {0} visible, {1} generated ({2} screens)" -f $rows, $lines, $Screens)
    if ($Manual) {
        Write-Host ("  drag       : manual, {0}s, measured {1}ms" -f $ManualSeconds, $elapsedMs)
    } else {
        Write-Host ("  drag       : {0} cycles, {1} ms, {2} Hz, speed={3} DIP/s, x={4}+/-{5}px @ {6}Hz" -f $Cycles,
            $elapsedMs, (1000.0 / $IntervalMs), $SpeedDipPerSecond, $xCenter, $xAmplitudePx, $XFrequencyHz)
        Write-Host ("  mouse      : {0} moves in {1} ms ({2:N0} Hz actual)" -f $mouseMoves, $moveDurationMs,
            $(if ($moveDurationMs -gt 0) { 1000.0 * $mouseMoves / $moveDurationMs } else { 0.0 }))
    }
    Write-Host ("  CPU        : {0:N1} ms, {1} cycles" -f ($cpuAfter - $cpuBefore), $cyclesDelta)
    if ($null -ne $logSummary -and $logSummary.present_frame_count -gt 0) {
        Write-Host ("  frame log  : max={0:N3}ms p95={1:N3}ms count={2}" -f $logSummary.present_frame_max_ms,
            $logSummary.present_frame_p95_ms, $logSummary.present_frame_count)
    }
    if ($wprStarted -or (Test-Path -LiteralPath $etlPath)) {
        Write-Host ("  ETW        : {0}" -f $etlPath)
    } elseif ($etwError) {
        Write-Host ("  ETW        : skipped ({0})" -f $etwError)
    }
    Write-Host ("  results    : {0}" -f $OutputDirectory)
    Write-Host ""
}
finally {
    if ($wprStarted) {
        try { & (Get-Command wpr.exe).Source -stop (Join-Path $OutputDirectory "corehost_scroll_failed.etl") *> $null } catch { }
    }
    if ($null -ne $process -and -not $process.HasExited) {
        try { & taskkill.exe /PID $process.Id /T /F *> $null } catch { }
    }
}
