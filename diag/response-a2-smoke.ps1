[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$taskRoot = Join-Path ([IO.Path]::GetTempPath()) ('response-a2-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $taskRoot | Out-Null
$exe = Join-Path $PSScriptRoot 'response-a2-observe.exe'
function Assert([bool]$Condition, [string]$Message) { if (-not $Condition) { throw $Message } }
function RunObserver([string[]]$Arguments) {
    $start = [Diagnostics.ProcessStartInfo]::new()
    $start.FileName = $exe
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    foreach ($item in $Arguments) { $start.ArgumentList.Add($item) }
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $process = [Diagnostics.Process]::Start($start)
    if (-not $process.WaitForExit(10000)) { $process.Kill(); $process.WaitForExit(); throw 'Observer exceeded 10-second watchdog' }
    $watch.Stop()
    $result = [pscustomobject]@{ ExitCode=$process.ExitCode; ElapsedMs=$watch.ElapsedMilliseconds; Stdout=$process.StandardOutput.ReadToEnd(); Stderr=$process.StandardError.ReadToEnd() }
    $process.Dispose()
    return $result
}
$csv = Join-Path $taskRoot 'passive.csv'
$passive = RunObserver @('--out', $csv, '--duration-ms', '1200')
Assert ($passive.ExitCode -eq 0) "Passive observer failed: $($passive.Stderr)"
Assert ($passive.Stdout -match 'QPC frequency=([1-9][0-9]*) ticks/s') 'Missing QPC frequency'
$rows = @(Import-Csv -LiteralPath $csv)
$overflow = @($rows | Where-Object event -eq 'queue_overflow')
Assert ($overflow.Count -eq 1 -and $overflow[0].object_id -eq '0') 'Passive overflow summary missing/nonzero'
Assert ((Get-Content -LiteralPath $csv -First 1) -eq 'qpc_callback_delivery_ticks,event,hwnd,pid,object_id,child_id,x,y') 'CSV header mismatch'
$hashBefore = (Get-FileHash -LiteralPath $csv -Algorithm SHA256).Hash
$refusal = RunObserver @('--out', $csv, '--duration-ms', '1')
Assert ($refusal.ExitCode -eq 3 -and $refusal.Stderr -match 'error=80') 'CREATE_NEW did not reject existing file'
Assert ((Get-FileHash -LiteralPath $csv -Algorithm SHA256).Hash -eq $hashBefore) 'Existing CSV changed'
$fixtureCsv = Join-Path $taskRoot 'fixture.csv'
$fixture = RunObserver @('--out', $fixtureCsv, '--fixture-overflow')
Assert ($fixture.ExitCode -eq 0) 'Overflow fixture failed'
$fixtureRows = @(Import-Csv -LiteralPath $fixtureCsv)
$fixtureOverflow = @($fixtureRows | Where-Object event -eq 'queue_overflow')
Assert ($fixtureRows.Count -eq 4096) 'Expected 4095 queue records plus one summary'
Assert ($fixtureOverflow.Count -eq 1 -and $fixtureOverflow[0].object_id -eq '7') 'Expected seven dropped fixture records'
Assert (@($fixtureRows | Where-Object { $_.event -notin @('other', 'queue_overflow') }).Count -eq 0) 'Fixture captured external events'

# Fixture: simulated short header write. short-header closes the real handle (exit 4);
# short-header-close-fail also simulates a failing close (exit 6). Neither injects input.
$fault4Csv = Join-Path $taskRoot 'fault-short.csv'
$fault4Run = RunObserver @('--out', $fault4Csv, '--fixture-fault', 'short-header')
Assert ($fault4Run.ExitCode -eq 4) "Short header fixture expected exit 4, got $($fault4Run.ExitCode)"
Assert ((Test-Path -LiteralPath $fault4Csv) -and (Get-Item -LiteralPath $fault4Csv).Length -eq 0) 'Short header fixture wrote a body'
$fault6Csv = Join-Path $taskRoot 'fault-close.csv'
$fault6Run = RunObserver @('--out', $fault6Csv, '--fixture-fault', 'short-header-close-fail')
Assert ($fault6Run.ExitCode -eq 6) "Close-failure fixture expected exit 6, got $($fault6Run.ExitCode)"
$badFaultCsv = Join-Path $taskRoot 'fault-bad.csv'
$badFaultRun = RunObserver @('--out', $badFaultCsv, '--fixture-fault', 'nonsense')
Assert ($badFaultRun.ExitCode -eq 2) 'Unknown fault fixture must be rejected'
Assert (-not (Test-Path -LiteralPath $badFaultCsv)) 'Rejected fixture created output'

# Fixture: local thread keeps posting WM_USER+1 to the loop thread. The loop must still
# exit at the deadline, and must still honour the stop flag before the deadline.
$floodDeadlineCsv = Join-Path $taskRoot 'flood-deadline.csv'
$floodDeadline = RunObserver @('--out', $floodDeadlineCsv, '--duration-ms', '400', '--fixture-flood')
Assert ($floodDeadline.ExitCode -eq 0) "Flood deadline run failed: $($floodDeadline.Stderr)"
Assert ($floodDeadline.ElapsedMs -lt 6000) "Flood deadline exit too slow: $($floodDeadline.ElapsedMs) ms"
Assert ((Get-Content -LiteralPath $floodDeadlineCsv -First 1) -eq 'qpc_callback_delivery_ticks,event,hwnd,pid,object_id,child_id,x,y') 'Flood deadline CSV header missing'
$floodStopCsv = Join-Path $taskRoot 'flood-stop.csv'
$floodStop = RunObserver @('--out', $floodStopCsv, '--duration-ms', '8000', '--fixture-flood-stop-ms', '300')
Assert ($floodStop.ExitCode -eq 0) "Flood stop run failed: $($floodStop.Stderr)"
Assert ($floodStop.ElapsedMs -lt 5000) "Flood stop exit too slow: $($floodStop.ElapsedMs) ms (duration was 8000 ms)"

# Copy the collector to TEMP; fake commands test its control flow without ETW.
$collector = Join-Path $taskRoot 'response-a2-logman.ps1'
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'response-a2-logman.ps1') -Destination $collector
$global:responseA2Calls = [Collections.Generic.List[string]]::new()
$global:responseA2Mock = $null
function global:logman.exe {
    $verb = [string]$args[0]
    $global:responseA2Calls.Add($verb)
    $global:LASTEXITCODE = 0
    switch ($verb) {
        'create' { if ($global:responseA2Mock.Case.FailVerb -eq 'create') { $global:LASTEXITCODE = 5 } }
        'start' {
            if ($global:responseA2Mock.Case.FailVerb -eq 'start') {
                $global:responseA2Mock.Active = $global:responseA2Mock.Case.PartialStart
                $global:LASTEXITCODE = 5
            } else { $global:responseA2Mock.Active = $true }
        }
        'stop' {
            $global:responseA2Mock.StopSawActive = $global:responseA2Mock.Active
            if ($global:responseA2Mock.Case.ThrowStop) { throw 'fixture stop exception' }
            if (-not $global:responseA2Mock.Active) { $global:LASTEXITCODE = 1 }
            $global:responseA2Mock.Active = $false
        }
        'delete' {
            $global:responseA2Mock.DeleteAttempts++
            if ($global:responseA2Mock.Case.ThrowDelete) { throw 'fixture delete exception' }
        }
    }
}
function global:Start-Sleep { param([int]$Seconds) $global:responseA2Calls.Add('sleep') }
$cases = @(
    @{ Name='success'; FailVerb=''; PartialStart=$false; ThrowStop=$false; ThrowDelete=$false },
    @{ Name='start'; FailVerb='start'; PartialStart=$false; ThrowStop=$false; ThrowDelete=$false },
    @{ Name='create'; FailVerb='create'; PartialStart=$false; ThrowStop=$false; ThrowDelete=$false },
    @{ Name='invalid-path'; FailVerb=''; PartialStart=$false; ThrowStop=$false; ThrowDelete=$false },
    @{ Name='partial-start'; FailVerb='start'; PartialStart=$true; ThrowStop=$false; ThrowDelete=$false },
    @{ Name='stop-exception'; FailVerb='start'; PartialStart=$true; ThrowStop=$true; ThrowDelete=$false },
    @{ Name='delete-exception'; FailVerb='start'; PartialStart=$true; ThrowStop=$false; ThrowDelete=$true },
    @{ Name='both-cleanup-exceptions'; FailVerb='start'; PartialStart=$true; ThrowStop=$true; ThrowDelete=$true }
)
try {
    foreach ($case in $cases) {
        $global:responseA2Calls.Clear()
        $global:responseA2Mock = @{ Case=$case; Active=$false; StopSawActive=$false; DeleteAttempts=0 }
        $outDir = Join-Path $taskRoot ('response-a2-' + $case.Name)
        if ($case.Name -eq 'invalid-path') { $outDir = Join-Path $taskRoot 'invalid' }
        $caughtMessage = $null
        try { & $collector -OutDir $outDir -ProviderGuid '00000000-0000-0000-0000-000000000001' -DurationSeconds 1 | Out-Null } catch { $caughtMessage = $_.Exception.Message }
        $expected = if ($case.Name -eq 'invalid-path') { '' } elseif ($case.FailVerb -eq 'create') { 'create' } elseif ($case.FailVerb -eq 'start') { 'create,start,stop,delete' } else { 'create,start,sleep,stop,delete' }
        Assert (($global:responseA2Calls -join ',') -eq $expected) "Wrong cleanup sequence: $($case.Name)"
        Assert (($null -ne $caughtMessage) -eq ($case.Name -ne 'success')) "Wrong error behavior: $($case.Name)"
        if ($case.FailVerb) {
            Assert ($caughtMessage -ceq "logman $($case.FailVerb) failed with exit code 5") "Original error replaced: $($case.Name): $caughtMessage"
        }
        if ($case.FailVerb -eq 'start' -or $case.Name -eq 'success') {
            Assert ($global:responseA2Mock.DeleteAttempts -eq 1) "Delete was not attempted exactly once: $($case.Name)"
        }
        if ($case.PartialStart) {
            Assert $global:responseA2Mock.StopSawActive "Stop did not observe partial-start residue: $($case.Name)"
        }
    }
}
finally {
    Remove-Item Function:\logman.exe, Function:\Start-Sleep -ErrorAction SilentlyContinue
    Remove-Variable responseA2Calls, responseA2Mock -Scope Global -ErrorAction SilentlyContinue
}
$report = [pscustomobject]@{
    TempRoot=$taskRoot; PassiveExit=$passive.ExitCode; PassiveElapsedMs=$passive.ElapsedMs; PassiveRows=$rows.Count; PassiveOverflow=0
    RefusalExit=$refusal.ExitCode; ExistingFileUnchanged=$true; FixtureExit=$fixture.ExitCode; FixtureRows=$fixtureRows.Count; FixtureDropped=7
    FaultShortHeaderExit=$fault4Run.ExitCode; FaultCloseFailExit=$fault6Run.ExitCode; BadFaultExit=$badFaultRun.ExitCode
    FloodDeadlineExit=$floodDeadline.ExitCode; FloodDeadlineMs=$floodDeadline.ElapsedMs; FloodStopExit=$floodStop.ExitCode; FloodStopMs=$floodStop.ElapsedMs
    LogmanFixtures=(($cases.Name -join '/') + ' PASS (mock only)'); RealEtwSessions=0
}
$report | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $taskRoot 'summary.json') -Encoding utf8
$report | ConvertTo-Json
