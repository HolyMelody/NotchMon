[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$OutDir,
    [Parameter(Mandatory=$true)][Guid]$ProviderGuid,
    [ValidateRange(1,60)][int]$DurationSeconds = 15
)
$ErrorActionPreference = 'Stop'
$diagRoot = [IO.Path]::GetFullPath($PSScriptRoot).TrimEnd('\') + '\'
$fullOut = [IO.Path]::GetFullPath($OutDir)
$leaf = Split-Path -Leaf $fullOut
if (-not $leaf.StartsWith('response-a2-', [StringComparison]::OrdinalIgnoreCase)) {
    throw 'OutDir must be a dedicated response-a2-* directory under diag.'
}
if (-not $fullOut.StartsWith($diagRoot, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'OutDir must be under this repository diag directory.'
}
if (-not (Test-Path -LiteralPath $fullOut -PathType Container)) {
    New-Item -ItemType Directory -Path $fullOut | Out-Null
}
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$runId = [Guid]::NewGuid().ToString('N')
$session = 'ResponseA2_' + $runId
$provider = $ProviderGuid.ToString('B')
$etl = Join-Path $fullOut ("trace-$stamp-$runId.etl")
if (Test-Path -LiteralPath $etl) { throw "Output already exists: $etl" }
$created = $false
$started = $false
try {
    & logman.exe create trace $session -o $etl -p $provider
    if ($LASTEXITCODE -ne 0) { throw "logman create failed with exit code $LASTEXITCODE" }
    $created = $true
    & logman.exe start $session -ets
    if ($LASTEXITCODE -ne 0) { throw "logman start failed with exit code $LASTEXITCODE" }
    $started = $true
    Write-Output "Capturing one provider $ProviderGuid for $DurationSeconds seconds: $etl"
    Start-Sleep -Seconds $DurationSeconds
}
finally {
    if ($created) {
        # A failed start can still leave a partially started ETW session.
        try {
            & logman.exe stop $session -ets | Out-Null
            if ($LASTEXITCODE -ne 0) {
                if ($started) { Write-Warning "logman stop returned $LASTEXITCODE" -WarningAction Continue }
                else { Write-Verbose "Stop after failed start returned $LASTEXITCODE (session may not have started)." }
            }
        } catch { Write-Warning "logman stop cleanup failed: $_" -WarningAction Continue }
        try {
            & logman.exe delete $session | Out-Null
            if ($LASTEXITCODE -ne 0) { Write-Warning "logman delete returned $LASTEXITCODE" -WarningAction Continue }
        } catch { Write-Warning "logman delete cleanup failed: $_" -WarningAction Continue }
    }
}
