[CmdletBinding()]
param([scriptblock]$ApiAdapter = $null)
# Acceptance adapter, NOT a production open-failure injector. Not executed in this revision.
# External adapter contract: param($Operation, $Context)
# PrepareOpenFailure: arrange A3's isolated fixture, queue Context.BatchIds; return one object.
# RecoverOpen: restore that fixture's open path; return one object.
# Export: invoke ExpExport wrapper; return @{ Code=0|1; OutDir=string }.
# Inspect: read actual fixture source/pending rows; return @{ SourceIds=@(...); PendingIds=@(...) }.
# Use only Context.DataRoot; source IDs must derive from row contents, not return-code claims.
# Repeated successful exports may create separate checkpoint packages. Exactly-once here
# means one persisted source row per queued batch member, not one export package forever.
$ErrorActionPreference = 'Stop'
$baseline = '264d9bc1023e0da9938d5466b6487c314f7baf32'
$originalHashes = [ordered]@{
    'src/nm_exp.cpp'='2610dd086ac67915c7e68517255cb5f433c11cd00cb2a5aa328a4c62a735b3cf'
    'src/nm_exp.h'='f47141168cc5b9fdeef86721c584b4ec1fa1c8d1b47b695959ce6323988234e1'
}
$repo = Split-Path -Parent $PSScriptRoot
$beforeSource = [ordered]@{}
foreach ($relative in $originalHashes.Keys) {
    $beforeSource[$relative] = (Get-FileHash -LiteralPath (Join-Path $repo $relative) -Algorithm SHA256).Hash
}
function Assert-Recovery([bool]$Condition, [string]$Message) { if (-not $Condition) { throw $Message } }
function Get-TreeDigest([string]$Root) {
    $entries = @(Get-ChildItem -LiteralPath $Root -Recurse -Force | Sort-Object FullName | ForEach-Object {
        $relative = [IO.Path]::GetRelativePath($Root, $_.FullName)
        if ($_.PSIsContainer) { 'D|' + $relative }
        else { 'F|' + $relative + '|' + $_.Length + '|' + (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }
    })
    return ($entries -join "`n")
}
function Assert-Ids($Actual, $Expected, [string]$Label) {
    $rows = @($Actual)
    Assert-Recovery ($rows.Count -eq @($Expected).Count) "$Label row count mismatch"
    Assert-Recovery (@($rows | Sort-Object -Unique).Count -eq $rows.Count) "$Label duplicate source IDs"
    Assert-Recovery (($rows | Sort-Object) -join ',' -ceq (($Expected | Sort-Object) -join ',')) "$Label members mismatch"
}
$tempRoot = Join-Path ([IO.Path]::GetTempPath()) ('a2-export-recovery-' + [Guid]::NewGuid().ToString('N'))
$dataRoot = Join-Path $tempRoot 'fixture'
New-Item -ItemType Directory -Path $dataRoot | Out-Null
$context = @{
    DataRoot=$dataRoot
    BatchId='synthetic-recovery-batch'
    BatchIds=@('synthetic-row-001','synthetic-row-002','synthetic-row-003')
    State=@{}
}
$mode = 'external-adapter-unverified'
if ($null -eq $ApiAdapter) {
    $mode = 'MOCK-ONLY'
    $ApiAdapter = {
        param($Operation, $Context)
        $state = $Context.State
        $source = Join-Path $Context.DataRoot 'synthetic-source.csv'
        switch ($Operation) {
            'PrepareOpenFailure' {
                # Logical mock flag only; A3 owns actual production failure injection.
                [IO.File]::WriteAllText($source, "id`r`n")
                $state.Pending = @($Context.BatchIds)
                $state.OpenAvailable = $false
                return @{ Ready=$true }
            }
            'RecoverOpen' { $state.OpenAvailable=$true; return @{ Ready=$true } }
            'Export' {
                if (-not $state.OpenAvailable) { return @{ Code=0; OutDir='' } }
                if ($state.Pending.Count) {
                    [IO.File]::AppendAllLines($source, [string[]]$state.Pending)
                    $state.Pending = @()
                }
                $package = Join-Path $Context.DataRoot ('checkpoint-' + [Guid]::NewGuid().ToString('N'))
                New-Item -ItemType Directory -Path $package | Out-Null
                Copy-Item -LiteralPath $source -Destination (Join-Path $package 'synthetic-source.csv')
                return @{ Code=1; OutDir=$package }
            }
            'Inspect' { return @{ SourceIds=@(Import-Csv -LiteralPath $source | ForEach-Object id); PendingIds=@($state.Pending) } }
            default { throw "Unknown adapter operation: $Operation" }
        }
    }
}
function Invoke-RecoveryApi([string]$Operation) {
    $result = @(& $ApiAdapter $Operation $context)
    Assert-Recovery ($result.Count -eq 1) "Adapter must return exactly one object: $Operation"
    return $result[0]
}
$report = [ordered]@{
    BaselineSha=$baseline; OriginalSourceHashes=$originalHashes; RunSourceHashes=$beforeSource
    Mode=$mode; TempRoot=$tempRoot; RealEtwSessions=0; UsesProductionData=$false
    Status='NOT_COMPLETED'; Checks=@()
}
try {
    $null = Invoke-RecoveryApi 'PrepareOpenFailure'
    $treeBefore = Get-TreeDigest $dataRoot
    $failed = Invoke-RecoveryApi 'Export'
    Assert-Recovery ($failed.Code -eq 0) 'Open failure must reject export'
    Assert-Recovery ($failed.OutDir -is [string] -and $failed.OutDir.Length -eq 0) 'Failed export must return an empty outDir'
    Assert-Recovery ((Get-TreeDigest $dataRoot) -ceq $treeBefore) 'Failed export changed fixture directory/content'
    $inspect = Invoke-RecoveryApi 'Inspect'
    Assert-Ids $inspect.SourceIds @() 'failed source'
    Assert-Ids $inspect.PendingIds $context.BatchIds 'failed pending batch'
    $report.Checks += 'open-failure: rejected, empty outDir, tree unchanged, pending preserved'

    $null = Invoke-RecoveryApi 'RecoverOpen'
    foreach ($attempt in 1..2) {
        $export = Invoke-RecoveryApi 'Export'
        Assert-Recovery ($export.Code -eq 1) "Recovered export failed, attempt $attempt"
        Assert-Recovery ($export.OutDir -is [string] -and $export.OutDir.Length -gt 0) 'Success must return outDir'
        $resolved = [IO.Path]::GetFullPath($export.OutDir)
        $prefix = [IO.Path]::GetFullPath($dataRoot).TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar
        Assert-Recovery ($resolved.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)) 'Export escaped isolated data root'
        Assert-Recovery (Test-Path -LiteralPath $resolved -PathType Container) 'Success outDir does not exist'
        $inspect = Invoke-RecoveryApi 'Inspect'
        Assert-Ids $inspect.SourceIds $context.BatchIds "recovery attempt $attempt source"
        Assert-Ids $inspect.PendingIds @() "recovery attempt $attempt pending"
    }
    $report.Checks += 'recovery/repeat: success with isolated outDir; same batch persisted exactly once; no pending rows'
    $report.Status = if ($mode -eq 'MOCK-ONLY') { 'PASS_MOCK_ONLY' } else { 'PASS_ADAPTER_CONTRACT_ONLY' }
}
catch { $report.Status='FAIL'; $report.Error=$_.Exception.Message; throw }
finally {
    $changed = @()
    foreach ($relative in $beforeSource.Keys) {
        if ((Get-FileHash -LiteralPath (Join-Path $repo $relative) -Algorithm SHA256).Hash -cne $beforeSource[$relative]) { $changed += $relative }
    }
    $report.SourceFilesChangedDuringRun = $changed
    if ($changed.Count) { $report.Status='FAIL_SOURCE_HASH_CHANGED' }
    $report | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $tempRoot 'acceptance-summary.json') -Encoding utf8
    $report | ConvertTo-Json -Depth 8
}
Assert-Recovery ($report.SourceFilesChangedDuringRun.Count -eq 0) 'Source hashes changed during fixture run'
# Integration: A3 supplies -ApiAdapter { param($Operation,$Context) ... } mapping its
# isolated fault-injected API wrapper to this contract. This script does not provide
# or exercise production open-failure injection. Current revision: Parser/static only.
