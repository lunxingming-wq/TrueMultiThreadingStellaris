#Requires -Version 7.2
# MIT. Read cumulative Windows CPU times of the single running Stellaris process.
# No process memory, thread settings, game files, window controls or network access.
[CmdletBinding()]
param(
    [ValidateRange(2,600)] [int] $Seconds = 30,
    [switch] $AsJson,
    [switch] $Samples
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
if (!$IsWindows) { throw 'Windows only / 仅限 Windows' }
if ($AsJson -and $Samples) { throw 'Choose JSON or samples / 两种输出只能选一种' }
$games=@(Get-Process -Name stellaris -ErrorAction SilentlyContinue)
if ($games.Count -ne 1) { throw 'Run one copy of Stellaris / 需要有且仅有一个群星进程' }
$game=$games[0]
$freq=[Diagnostics.Stopwatch]::Frequency

function Get-StellarisCpuSample([Diagnostics.Process] $GameProcess) {
    if ($GameProcess.HasExited) { throw 'Stellaris exited / 游戏已退出' }
    $GameProcess.Refresh()
    $start=[Diagnostics.Stopwatch]::GetTimestamp()
    $cpu=$GameProcess.TotalProcessorTime.TotalSeconds
    $threads=@{}
    $skipped=0
    foreach ($thread in $GameProcess.Threads) {
        try {
            # Distinguish a recycled Windows thread ID from the thread it previously identified.
            $identity=$thread.Id.ToString()+'-'+$thread.StartTime.ToUniversalTime().Ticks
            $threads[$identity]=$thread.TotalProcessorTime.TotalSeconds
        } catch { $skipped++ }
        finally { $thread.Dispose() }
    }
    $end=[Diagnostics.Stopwatch]::GetTimestamp()
    if ($GameProcess.HasExited) { throw 'Stellaris exited / 游戏已退出' }
    [pscustomobject]@{Tick=$start;Cpu=$cpu;Counters=$threads;Misses=$skipped;ScanSeconds=($end-$start)/$freq}
}

try {
    $first=Get-StellarisCpuSample $game
    $prev=$first
    $totals=@{}
    $labels=@{}
    $skips=$first.Misses
    $cost=$first.ScanSeconds
    $count=0
    $peak=0.0
    while ($count -lt $Seconds) {
        Start-Sleep -Milliseconds 1000
        if ($game.HasExited -and $Samples) { break }
        $curr=Get-StellarisCpuSample $game
        $elapsed=($curr.Tick-$prev.Tick)/$freq
        $busy=$curr.Cpu-$prev.Cpu
        if ($elapsed -le 0 -or $busy -lt 0) { throw 'Invalid counter interval / 无效的计时间隔' }
        $top=0.0
        $topKey=''
        $tracked=0.0
        $matched=0
        foreach ($key in $curr.Counters.Keys) {
            if (!$prev.Counters.ContainsKey($key)) { continue }
            $delta=$curr.Counters[$key]-$prev.Counters[$key]
            if ($delta -lt 0) { continue }
            $matched++
            $tracked+=$delta
            if ($delta -gt $top) { $top=$delta; $topKey=$key }
            if (!$totals.ContainsKey($key)) { $totals[$key]=0.0 }
            $totals[$key]+=$delta
        }
        if (!$matched) { throw 'No readable continuous thread counters / 不能读取连续线程计时' }
        $skips+=$curr.Misses
        $cost+=$curr.ScanSeconds
        $count++
        $peak=[Math]::Max($peak,$top/$elapsed)
        if ($Samples) {
            # Local ordinals reveal repeat leaders without exposing thread IDs.
            if ($topKey -and !$labels.ContainsKey($topKey)) { $labels[$topKey]=$labels.Count+1 }
            $topOrdinal=if ($topKey) { $labels[$topKey] } else { 0 }
            [pscustomobject]@{
                StartQpc=$prev.Tick
                EndQpc=$curr.Tick
                Frequency=$freq
                Seconds=$elapsed
                CpuSeconds=$busy
                TopThreadSeconds=$top
                LocalLeader=$topOrdinal
                TrackedThreadSeconds=$tracked
                MatchedThreads=$matched
                Skipped=$curr.Misses
                ScanMilliseconds=$curr.ScanSeconds*1000
            }
        }
        $prev=$curr
    }
    if ($Samples) { return }
    $duration=($prev.Tick-$first.Tick)/$freq
    $total=$prev.Cpu-$first.Cpu
    if ($total -le 0) { throw 'No measured CPU time / 未测得游戏 CPU 时间' }
    $values=$totals.Values | Measure-Object -Maximum -Sum
    $report=[pscustomobject]@{
        DurationSeconds=[Math]::Round($duration,2)
        ProcessCpuSeconds=[Math]::Round($total,2)
        LogicalCpuEquivalents=[Math]::Round($total/$duration,3)
        BusiestThreadPctOfOneCpu=[Math]::Round(100*$values.Maximum/$duration,1)
        BusiestThreadShareOfProcessPct=[Math]::Round(100*$values.Maximum/$total,1)
        PeakOneIntervalThreadPct=[Math]::Round(100*$peak,1)
        TrackedToProcessPct=[Math]::Round(100*$values.Sum/$total,1)
        SkippedThreadReads=$skips
        MeanScanMilliseconds=[Math]::Round($cost*1000/($count+1),2)
    }
    if ($AsJson) { $report | ConvertTo-Json } else { $report }
} finally { $game.Dispose() }
