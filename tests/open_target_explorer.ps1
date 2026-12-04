param([Parameter(Mandatory)][string]$Root, [Parameter(Mandatory)][string]$Evidence,
      [ValidateRange(1, 8)][int]$Requests = 8)
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
. "$PSScriptRoot/open_target_request.ps1"
$taskComErrors = @{}
function Write-ExplorerFailureSnapshot([object]$Snapshot) {
    try {
        [System.IO.Directory]::CreateDirectory($Evidence) > $null
        $taskOutput = Join-Path $Evidence "observer-$taskIndex.json"
        [System.IO.File]::WriteAllText("$taskOutput.tmp", ($Snapshot | ConvertTo-Json -Depth 8))
        [System.IO.File]::Move("$taskOutput.tmp", $taskOutput, $true)
        Write-Host ('Owned Explorer polling snapshot: ' + $taskOutput)
    } catch {
        Write-Host ('Owned Explorer polling snapshot failed: ' + $_.Exception.Message)
    }
}
function Write-ExplorerPollingError([System.Management.Automation.ErrorRecord]$Failure, [string]$Operation,
                                    [switch]$DuringCleanup) {
    $taskException = $Failure.Exception.GetBaseException()
    $taskResult = '{0:X8}' -f $taskException.HResult
    # Navigation and window destruction can temporarily reject or disconnect
    # these read-only COM queries. Other observation failures must stay fatal.
    $taskTransient = $taskException -is [System.Runtime.InteropServices.COMException] -and
        $taskResult -in @('80010001', '80010108', '8001010A', '800401FD')
    if (-not $taskTransient -and -not $DuringCleanup) { throw $Failure }
    $taskKey = "$Operation/$taskResult/$($taskException.Message)"
    if (-not $taskComErrors.ContainsKey($taskKey)) {
        $taskComErrors[$taskKey] = 0
        Write-Warning "Explorer $Operation COM query failed (HRESULT $taskResult): $($taskException.Message)"
    }
    $taskComErrors[$taskKey]++
}
$taskShell = New-Object -ComObject Shell.Application
$taskExisting = @{}
foreach ($taskWindow in $taskShell.Windows()) { $taskExisting[[string]$taskWindow.HWND] = $true }
[System.IO.File]::WriteAllText((Join-Path $Root 'explorer-ready'), 'ready')
$taskRequested = @{}
try {
for ($taskIndex = 1; $taskIndex -le $Requests; $taskIndex++) {
    $taskRequest = Join-Path $Root "folder-request-$taskIndex"
    $taskRequestStartedUtc = [DateTime]::UtcNow.ToString("O")
    $taskWatch = [System.Diagnostics.Stopwatch]::StartNew()
    while (-not (Test-Path -LiteralPath $taskRequest)) {
        if ($taskWatch.Elapsed.TotalSeconds -gt 30) { throw 'Owned folder request did not arrive' }
        Start-Sleep -Milliseconds 20
    }
    $taskRequestReceivedUtc = [DateTime]::UtcNow.ToString("O")
    $taskRequestWaitMilliseconds = $taskWatch.Elapsed.TotalMilliseconds
    $taskLines = @(Read-ExplorerRequest $taskRequest)
    $taskDirectory = $taskLines[0]
    $taskRequested[$taskDirectory] = $true
    $taskItem = $taskLines[1]
    $taskCaller = if ($taskLines.Length -gt 2) { [uint32]$taskLines[2] } else { 0 }
    $taskCancelled = $taskLines.Length -gt 3 -and $taskLines[3] -eq 'cancelled'
    if (-not ([System.IO.Path]::GetFullPath($taskDirectory).StartsWith([System.IO.Path]::GetFullPath($Root), [StringComparison]::OrdinalIgnoreCase))) {
        throw 'Folder observation must remain inside the owned fixture root'
    }
    $taskWatch.Restart()
    $taskObservationStartedUtc = [DateTime]::UtcNow.ToString("O")
    $taskMatched = $null
    $taskObserved = @{}
    while ($null -eq $taskMatched -and $taskWatch.Elapsed.TotalSeconds -lt 15) {
        foreach ($taskWindow in $taskShell.Windows()) {
            try {
                if ($taskExisting.ContainsKey([string]$taskWindow.HWND)) { continue }
                $taskActualDirectory = [string]$taskWindow.Document.Folder.Self.Path
                if (-not $taskActualDirectory.StartsWith([System.IO.Path]::GetFullPath($Root), [StringComparison]::OrdinalIgnoreCase)) { continue }
                $taskSelected = @($taskWindow.Document.SelectedItems() | ForEach-Object { $_.Path })
                $taskObserved[[string]$taskWindow.HWND] = @{ directory = $taskActualDirectory; selected = $taskSelected }
                if ($taskActualDirectory -ine $taskDirectory) { continue }
                if ($taskCancelled) {
                    if ($taskSelected.Count -ne 0) { throw 'Destroyed owner must cancel its pending item selection' }
                    $taskCancellationObservationMilliseconds = 500
                    if ($taskWatch.Elapsed.TotalMilliseconds -lt $taskCancellationObservationMilliseconds) { continue }
                    $taskMatched = $taskWindow
                    break
                }
                if ([string]::IsNullOrEmpty($taskItem) -or $taskSelected -contains $taskItem) { $taskMatched = $taskWindow; break }
            } catch { Write-ExplorerPollingError $_ 'selection' }
        }
        if ($null -eq $taskMatched) { Start-Sleep -Milliseconds 20 }
    }
    if ($null -eq $taskMatched) {
        # Persist known observations before any further COM query or expensive capture.
        $taskFailure = [ordered]@{ request = $taskIndex; expected_directory = $taskDirectory;
            expected_item = $taskItem; caller_pid = $taskCaller; cancelled = $taskCancelled;
            request_started_utc = $taskRequestStartedUtc; request_received_utc = $taskRequestReceivedUtc;
            request_wait_ms = $taskRequestWaitMilliseconds; observation_started_utc = $taskObservationStartedUtc;
            observation_finished_utc = [DateTime]::UtcNow.ToString("O"); observation_elapsed_ms = $taskWatch.Elapsed.TotalMilliseconds;
            windows = $taskObserved; polling_errors = $taskComErrors; readiness = @{} }
        Write-ExplorerFailureSnapshot $taskFailure
        Write-Host ('Owned folder observations: ' + ($taskObserved | ConvertTo-Json -Compress))
        Write-Host ('Explorer polling errors: ' + ($taskComErrors | ConvertTo-Json -Compress))
        $taskReadiness = @{}
        try {
            foreach ($taskWindow in $taskShell.Windows()) {
                $taskHandle = [string]$taskWindow.HWND
                if (-not $taskObserved.ContainsKey($taskHandle)) { continue }
                $taskReadiness[$taskHandle] = @{ ready_state = $taskWindow.ReadyState; busy = $taskWindow.Busy }
            }
        } catch {
            $taskException = $_.Exception.GetBaseException()
            $taskFailure.readiness_error = @{ hresult = '{0:X8}' -f $taskException.HResult; message = $taskException.Message }
            Write-Host ('Owned Explorer readiness query failed: {0:X8} {1}' -f $taskException.HResult, $taskException.Message)
        }
        $taskFailure.readiness = $taskReadiness
        Write-ExplorerFailureSnapshot $taskFailure
        Write-Host ('Owned Explorer readiness: ' + ($taskReadiness | ConvertTo-Json -Compress))
        & "$PSScriptRoot/open_target_explorer_capture.ps1" -Root $Root -Evidence $Evidence `
            -Directory $taskDirectory -Item $taskItem -Request $taskIndex -CallerPid $taskCaller -Shell $taskShell -Existing $taskExisting
        throw "Native Explorer did not select the owned item: $taskItem"
    }
    $taskRecord = [ordered]@{ hwnd = [string]$taskMatched.HWND; directory = $taskDirectory;
        selected = $taskItem; cancelled = $taskCancelled }
    if ($taskCancelled) { $taskRecord.selected = @() }
    Write-Host ('PASS: native Explorer ' + ($taskRecord | ConvertTo-Json -Compress))
    # Reverify immediately before closing only the newly created owned-folder window.
    if (-not $taskExisting.ContainsKey([string]$taskMatched.HWND) -and $taskMatched.Document.Folder.Self.Path -ieq $taskDirectory) {
        $taskClosingHandle = [string]$taskMatched.HWND
        $taskMatched.Quit()
        $taskCloseWatch = [System.Diagnostics.Stopwatch]::StartNew()
        do {
            $taskStillPresent = $false
            foreach ($taskWindow in $taskShell.Windows()) {
                try { if ([string]$taskWindow.HWND -eq $taskClosingHandle) { $taskStillPresent = $true } }
                catch { Write-ExplorerPollingError $_ 'closing' }
            }
            if ($taskStillPresent) { Start-Sleep -Milliseconds 20 }
        } while ($taskStillPresent -and $taskCloseWatch.Elapsed.TotalSeconds -lt 5)
        if ($taskStillPresent) { throw 'Owned Explorer window must finish closing before the next selection request' }
    }
    # Publish only after the complete acknowledgement is closed; the native
    # reader checks existence before independently reading the exact bytes.
    $taskDone = Join-Path $Root "folder-done-$taskIndex"
    [System.IO.File]::WriteAllText("$taskDone.tmp", "ok`n")
    [System.IO.File]::Move("$taskDone.tmp", $taskDone)
}

} finally {
    foreach ($taskWindow in $taskShell.Windows()) {
        try {
            if (-not $taskExisting.ContainsKey([string]$taskWindow.HWND) -and
                $taskRequested.ContainsKey([string]$taskWindow.Document.Folder.Self.Path)) {
                $taskWindow.Quit()
            }
        } catch { Write-ExplorerPollingError $_ 'cleanup' -DuringCleanup }
    }
}
