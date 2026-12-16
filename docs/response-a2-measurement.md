# Response A2: external interaction observation

This prototype records three signals in a standalone observer process:

- low-level left-button down/up with QPC ticks and the window under the pointer;
- EVENT_SYSTEM_FOREGROUND changes;
- EVENT_OBJECT_SHOW notifications for shown windows.

It does not inject input, edit NotchMon, read NotchMon's data directory, or call the product's command/message interfaces. Create a fresh isolated directory for each run, then pass a new CSV path there:

~~~powershell
New-Item -ItemType Directory -Path .\diag\response-a2-run-01
.\diag\response-a2-observe.exe --out .\diag\response-a2-run-01\events.csv --duration-ms 3000
~~~

The program opens the CSV with CREATE_NEW, so it refuses to overwrite an existing run. It exits after 10 seconds by default; --duration-ms accepts 1–10000. Ctrl+C also stops it, although the automated smoke test uses the deadline path. Use raw qpc_callback_delivery_ticks and the printed QPC frequency to compute intervals; timestamps from one observer share a monotonic clock. WinEvent notifications arrive asynchronously, so these are callback delivery times, not kernel event timestamps. Every clean run ends with a queue_overflow row whose object_id is the dropped record count (including zero). Hook setup failure exits 5; output/flush failure exits 6.

For a taskbar click, mouse_down/mouse_up to object_show gives an observer delivery interval for a window-show notification, not a first visible frame. A WM_PAINT return or show event cannot establish that DWM composed a frame. Confirm the actual first frame with a separate desktop capture or frame trace and keep that value distinct. The observer cannot see panel pixels by itself.

For real applications, foreground events mark focus changes; they do not establish completion of a user task. A task-specific completion signal or visible frame is still needed before claiming an application response benefit. A NotchMon click or WM receipt is only evidence that NotchMon handled its own input.

An optional message-pump probe is available with --probe-ms N (1–1000); it sends WM_NULL to the foreground window and records return or timeout. It is disabled by default because it adds synchronous messages and measures only window-thread responsiveness. The current schema stores probe duration in object_id ticks; do not mix these rows with foreground-to-task completion latency. Prefer low frequency and compare runs with the probe disabled if its effect matters.

## Isolated smoke test, 2026-12-15

Reproducible commands from the repository root (PowerShell 7):

~~~powershell
& 'E:/app/MinGW/bin/g++.exe' -O2 -Wall -Wextra -municode -finput-charset=UTF-8 -o diag/response-a2-observe.exe diag/response-a2-observe.cpp -luser32
pwsh -NoProfile -File diag/response-a2-smoke.ps1
~~~

The harness creates a fresh TEMP data root, starts the observer with --duration-ms 1200 and no WM_NULL probe, waits at most 10 seconds, then verifies CSV output and CREATE_NEW. It starts no user application, injects no input, and creates no ETW session. The overflow fixture (--fixture-overflow) installs no hooks and only enqueues in-memory synthetic records. It verifies ring capacity and serialization without injecting Windows input or creating user actions. The logman fixture copies the collector script to TEMP and shadows logman.exe and Start-Sleep within a disposable PowerShell process; it tests control flow, not provider availability or actual ETW collection.

Observed result in TEMP/response-a2-8223f061f5e04b0bbe444d39009c5ce0:

- Passive run: exit 0, 2095 ms process wall time for a 1200 ms loop deadline, two CSV rows including one overflow summary; dropped count 0. This checks observer plumbing, not latency accuracy or a taskbar click. No click or application switch was requested.
- Existing-path run: exit 3, Win32 error 80, SHA-256 of the original CSV unchanged.
- Overflow fixture: exit 0, 4096 CSV rows = 4095 queue records plus one summary with dropped count 7.
- Collector fixture: success path create/start/sleep/stop/delete; start failure create/start/delete; create failure create only; invalid output path invokes no logman command. All PASS.
- g++ -Wall -Wextra emitted no warnings. PowerShell parser accepted the harness; both .ps1 files have UTF-8 BOM. No deployment, commit, or push.

Raw smoke CSVs and summary.json remain under that isolated TEMP root. Their incidental window event is not a product performance result. Ctrl+C handling, actual overflow under real input, first visible frame, real application task completion, and real ETW collection remain unvalidated.

## Static follow-up awaiting a shared validation window

After commit 64d9fdf, A0 reported a passing smoke rerun with 7401 ms normal process wall time. That is functional evidence only, not a response-time or product-benefit result.

The source now rejects short header writes (exit 4), reports output-handle close failure (exit 6), and checks stop/deadline before each PeekMessage call and again before dispatch, plus before any optional probe after draining. This prevents a continuously replenished message queue from monopolizing the inner loop. The deadline remains a cooperative observation limit: scheduling, callback execution, synchronous writes, optional WM_NULL, flush, and shutdown can delay process exit; it is not a hard ten-second wall-time guarantee.

These follow-up source changes have not been compiled or executed. The tracked observer executable remains the 64d9fdf binary and does not include them. Pending A0's shared resource window and independent-review findings: rebuild once, rerun the existing isolated smoke, check continuous local message delivery with a fixture for deadline/stop exit, and fault-inject short header write / close failure to verify exit codes 4 / 6. Do not use response timing to infer product benefit.

The subsequent collector fix uses a GUID in the ETL filename and always attempts stop then delete after a successful create, including when start fails. Cleanup exceptions are reported without replacing the original start error; a nonzero stop result after failed start is logged as an expected possibility. The smoke fixture now expects create/start/stop/delete for start failure. This collector/fixture revision has only been statically reviewed, not executed. Pending validation must also inject a partially started session and cleanup failures, confirm delete is still attempted, and check that the original start error survives.

The harness now includes unexecuted mock cases for partial start, stop exception, delete exception, and both cleanup exceptions. Each models an active session after failed start, checks that stop sees that residue, asserts a single delete attempt even when stop throws, and requires the exact original start-error message after cleanup. The normal failed-start case also models an expected nonzero stop result for a session that never started. These are PowerShell function mocks only: they create no ETW sessions and cannot establish real logman/provider behavior. Only static review and Parser validation are authorized in this revision; run all cases once in A0's shared validation window.

## Rebuild and fixture verification, 2026-12-16

This section supersedes the pending-rebuild statements above. The observer source was rebuilt with g++ 11.5.0 (MinGW-w64 x86_64-msvcrt-posix-seh) using `-O2 -Wall -Wextra -municode -finput-charset=UTF-8` and no warnings. The rebuild was done in two steps so the pre-existing source could be confirmed to build before the new fixture flags were added:

- step 1: original source rebuilt to `build/response-a2-observe.step1.exe` (116 823 bytes, SHA-256 `92ffb16e54758b8678657d1011b228951be359282e45d293ec6c3067dda04e61`); smoke summary in `out/smoke-step1.txt`.
- step 2: source with the new fixture flags compiled to `build/response-a2-observe.step2.exe` (119 895 bytes, SHA-256 `fc691b516e154fd1f8f9fa5a2d38f179b4b83c47a01caa1004a46b40f041645a`); smoke summary in `out/smoke-step2.txt`.

The tracked `diag/response-a2-observe.exe` (119 895 bytes, SHA-256 `fc691b516e154fd1f8f9fa5a2d38f179b4b83c47a01caa1004a46b40f041645a`) is byte-identical to the step 2 build, so the tracked binary now includes the short-header, close-failure, flood-stop and argument-check changes previously recorded as source-only. The source file has SHA-256 `218fae70cbf759f8cda4f742112d6aea7cb0959395521909b83ad28f35a7285a` and the smoke harness `681621884192239d1880df6e6205e2a5dc482bbae0cc7118918b8cc63178c218`.

New fixture flags and their semantics:

- `--fixture-fault short-header`: after creating the output file, closes the real handle and returns exit 4 to simulate a short header write. The CSV file is created but left at zero bytes.
- `--fixture-fault short-header-close-fail`: same as above, and returns exit 6 instead of 4 to simulate a failing handle close after the short header write.
- `--fixture-fault <anything else>`: rejected with usage exit 2 before any output file is created.
- `--fixture-flood`: spawns a local thread that posts `WM_USER+1` to the observer's own thread in a tight loop so the message queue is continuously replenished; the observer must still leave at its `--duration-ms` deadline. No input is injected, no hooks are installed and no external window is targeted.
- `--fixture-flood-stop-ms N` (1–10000): implies `--fixture-flood` and sets the stop flag after N ms, so the observer must honour the stop flag before the deadline. Values outside the range exit 2.

All fixture modes are control-flow simulations only. Fault modes return before any hook is installed; flood modes keep the normal passive hooks (mouse, foreground, show) but inject no input, target no external window, start no application, and create no ETW session. They verify that the loop exits under a continuously replenished local queue, the argument checks fire and the exit codes are produced; they do not measure response latency, real queue overflow under user input, or any product benefit.

Observed result of the step 2 smoke run (isolated `TEMP/response-a2-06dde1848dfd43fa9d78f15baab90abe`, summary copied to `out/smoke-step2.txt`):

- Passive run, `--duration-ms 1200`, no probe: exit 0, 2085 ms process wall time, 1 CSV row plus the overflow summary, dropped count 0.
- Existing-path run: exit 3, SHA-256 of the original CSV unchanged.
- Overflow fixture: exit 0, 4096 CSV rows, dropped count 7.
- Short-header fault: exit 4, zero-byte output file. Close-failure fault: exit 6. Unknown fault value: exit 2 with no output file created.
- Flood to deadline: exit 0, 675 ms wall time for a 400 ms deadline. Flood with stop at 300 ms: exit 0, 565 ms wall time for an 8000 ms deadline, confirming the stop flag is checked even while the queue is continuously replenished.
- Collector mock fixtures (success, start failure, create failure, invalid path, partial start, stop exception, delete exception, both cleanup exceptions): all PASS, mock only. Real ETW sessions created: 0.

For comparison, the step 1 run of the original source gave PassiveExit 0 at 1778 ms, RefusalExit 3, FixtureExit 0 with 4096 rows and dropped 7, and the same collector mock results; see `out/smoke-step1.txt`.

Boundaries are unchanged from the sections above: these numbers are functional plumbing and exit-code evidence, not response latency or a product benefit result. Ctrl+C handling, real queue overflow under user input, first visible frame, real application task completion, real logman/ETW collection, and the WPR status `0xc5585011` remain unvalidated.

## WPR failure fallback

No Microsoft source located in this review defines the meaning of 0xc5585011; preserve it as the observed WPR status and do not infer a cause. If an ETW trace is still needed, use logman with one known provider, a unique session name, a short capture, and an isolated ETL output path. The helper script is diag/response-a2-logman.ps1. It requires a provider GUID and an output directory named response-a2-* under diag, runs for at most 60 seconds, then stops and deletes its unique session. ETW session creation can still fail for ETW-level reasons. Do not collect a broad profile as a substitute for a failed WPR run.

Verify provider identity and required keywords before capture. An ETL can contain system activity beyond the target process; keep it with run metadata and handle it accordingly.

## Evidence boundary

This worktree was synchronized at d6eb2a1; its diag/ has no current ui.log, screenshot, or ETL trace. Historical docs describe 7,125 ms NotchMonTaskBar paint and 27,390 ms UpdateLayeredWindow work under pressure, but those are prior-version observations, not an A2 baseline. Main-thread synchronization reports newer observations of 5,657 ms taskbar paint, 5,750 ms health timer, and a status CLI timeout; these were not independently reproduced in this worktree.

Microsoft references:

- [QPC high-resolution timestamps](https://learn.microsoft.com/en-us/windows/win32/sysinfo/acquiring-high-resolution-time-stamps)
- [SetWinEventHook](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwineventhook)
- [Foreground event constants](https://learn.microsoft.com/en-us/windows/win32/winauto/event-constants)
- [WPR and ETW overview](https://learn.microsoft.com/en-us/windows-hardware/test/wpt/introduction-to-wpr)
- [logman create trace](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/logman-create-trace)
- [logman start and stop](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/logman-start-stop)
- [Microsoft Q&A on 0xc5585011](https://learn.microsoft.com/en-us/answers/questions/3803574/windows-performance-recorder-error-code-0xc5585011)

## Observer audit and cost re-check, 2026-12-16

Scope: static cross-check of `diag/response-a2-observe.cpp` (185 lines, baseline 6aebe53) against the integration design sections 1–2, 5.1 and 6.1, plus one real passive run and the isolated smoke harness rerun.

### Closed matches

- CSV header and column order: source L128 `qpc_callback_delivery_ticks,event,hwnd,pid,object_id,child_id,x,y`; eight columns, types match the 2.1 schema (qpc int64, event string, hwnd hex, pid uint32, object_id uint32, child_id uint32, x/y int32).
- Event set: L36–47 branches cover `mouse_down`, `mouse_up`, `foreground`, `object_show`, `queue_overflow`, `wm_null_ok`, `wm_null_timeout`, `other`; closed against 2.2.
- Clock: QPC sampled L49/L170; frequency L121, printed L150; no wall-clock field is written.
- Argument ranges: `--duration-ms` 1–10000 (L109–111), `--probe-ms` 0–1000 (L113–115), defaults L93.
- Hooks: mouse L141, foreground L142, show L143, `WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS`; non-matching mouse messages pass through L65.
- Ring: capacity 4096 L9, record L8, dropped counter L12, overflow L51, summary row L178.
- Exit codes 3/4/6: L119–120, L129–131, L182–183; the summary row is still written on the hook-failure stop path.

### Discrepancies and documentation gaps

1. Run metadata (design 2.3): the table lists `qpc_frequency`, `duration_ms`, `probe_ms`, `exit_code`, `dropped` as stdout/record-header metadata. Source L150 prints only QPC frequency and the output path; `duration_ms`/`probe_ms` are CLI arguments (L109–115), `exit_code` is the process return code, and `dropped` lives in the CSV summary row `object_id` (L178). Suggested redesign: split metadata into stdout fields, CLI arguments, process exit code, and CSV summary field; drop the "stdout 与记录头一致" wording.
2. Exit 5 hook failure (design 6.1): design says "降级为无钩子运行"; source L144 sets exit code 5 and the stop flag immediately, so it halts rather than continuing hookless observation; the buffer is still drained and the summary row written before cleanup L178–181. Suggested wording: halt on hook setup failure, still write the summary row, then unhook and exit 5.
3. Exit 2 not listed in 6.1: usage/argument errors return 2 at L102 (unknown fault), L106 (flood-stop-ms range), L111 (duration range), L115 (probe range), L116 (unknown argument), L118 (missing `--out`); no output file is created. Suggested adding a 6.1 row for exit 2.
4. `dropped` width: design 2.3 marks `dropped` uint64 while 2.1 marks `object_id` uint32. Source L12 keeps `g_dropped` uint64 but L178 casts to DWORD before serialization; `Record.objectId` is DWORD (L8). Overflow counts above 2^32−1 would truncate; unreachable with the 4096 ring. Align the schema wording, or widen the column in source.
5. Probe row empty-foreground branch: L166–170 record a `wm_null_timeout` with hwnd=0/pid=0 when `GetForegroundWindow()` returns 0; 1.1 documents only the WM_NULL send to the current foreground window. Suggested noting the empty-foreground mapping.
6. Fixture CLI flags (`--fixture-overflow`, `--fixture-flood`, `--fixture-flood-stop-ms`, `--fixture-fault`) are exercised by the smoke harness but are not listed in sections 1–2/5.1/5.3.
7. Clock-error path: the 6.1 `clock_error` status belongs to the pairing layer; the observer does not check QPC frequency for zero (L121 unchecked) and has no clock-error exit code.

### Passive run, 2026-12-16

- Command: `response-a2-observe.exe --out observe/<stamp>/events.csv --duration-ms 5000`, probe disabled, no input injected, CREATE_NEW path.
- Exit 0; wall 6020 ms (deadline 5000 ms; cooperative deadline, not a hard wall-clock guarantee); CPU 0.0 ms user / 31.25 ms kernel (≈0.52% of one core over the wall window); peak working set 5904 KB (32 KB current after exit, 1561 page faults); QPC frequency 10,000,000 ticks/s.
- CSV: 1 row (queue_overflow summary), dropped 0. Theoretical ring buffer 4096 × 48 B ≈ 192 KiB; peak working set is loader/heap overhead on top of that.
- A concurrent `cl` compile process was observed during the run; no other observer flow was active.
- Budget verdicts: within the 10000 ms upper bound; passive dropped 0; event count consistent with an idle passive run. The 0.3% single-core resident target in 5.2 applies to the product, not this short-lived detached observer.

### Fixture rerun, 2026-12-16

Smoke harness rerun exit 0: passive exit 0 (3437 ms, 1 row, dropped 0); existing-path refusal exit 3 with the original CSV unchanged; overflow fixture exit 0, 4096 rows, dropped 7; short-header exit 4 (zero-byte file); close-failure exit 6; unknown fault exit 2 with no output file; flood-to-deadline exit 0 (1693 ms); flood-stop exit 0 (1365 ms); eight logman mock cases PASS, real ETW sessions 0.

Exit 5 (hook setup failure) is not covered by any fixture: source path L144 reviewed statically only; no fault injection executed (NOT RUN).
