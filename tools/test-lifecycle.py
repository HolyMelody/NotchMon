"""Exercise the real owned-thread shutdown helpers in isolated Win32 workers."""
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
SOURCE = (ROOT / "src/NotchMon.cpp").read_text(encoding="utf-8-sig")


def function(name):
    match = re.search(
        r"(?:static )?(?:bool|void|int WINAPI|DWORD WINAPI)\s+" + re.escape(name)
        + r"\([^;]*?\)\s*\{", SOURCE
    )
    assert match, f"missing function: {name}"
    end, depth = match.end(), 1
    while depth:
        depth += (SOURCE[end] == "{") - (SOURCE[end] == "}")
        end += 1
    return SOURCE[match.start():end]


join = function("JoinOwned")
stops = {name: function(name) for name in
         ("UiLogStop", "IoThreadStop", "SampleThreadStop", "IdleThreadStop")}
idle_proc = function("IdleThreadProc")
app_stop = function("AppWorkersStop")
ledger = function("LedgerThread")
watch = function("UiWatchThread")
entry = function("wWinMain")

for name, body in stops.items():
    owner = {"UiLogStop": "g_thLog", "IoThreadStop": "g_thIo",
             "SampleThreadStop": "g_thSamp", "IdleThreadStop": "g_thIdle"}[name]
    assert body.index(f"JoinOwned({owner}") < body.index("CloseHandle("), name
    assert re.search(r"if\s*\(\s*!JoinOwned\([^;]+\)\s*\)\s*return false", body), name
    assert "WaitForSingleObject" not in body, name
assert idle_proc.index("ExpSampleFlush()") > idle_proc.rindex("ExpSample(")
assert "ExpSampleFlush()" not in stops["IdleThreadStop"]
assert "!ShuttingDown() && g_expReady && s1 < 5000" in idle_proc
first_join = app_stop.index("JoinOwned(")
for flag in ("g_sampQuit", "g_thQuit", "g_ioQuit"):
    assert app_stop.index(flag) < first_join, flag
assert 'JoinOwned(g_thLedger, "ledger")' in app_stop
assert 'JoinOwned(g_thWatch, "watch")' in app_stop
assert "g_evShutdown, 500" in watch and "g_evShutdown, 2000" in ledger
assert "#ifndef NM_DIAGNOSTIC" in entry
assert 'wcsstr(GetCommandLineW(), L"--panel")' in entry
assert "TerminateThread" not in SOURCE

code = r'''#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <cstring>
static HANDLE g_thLog, g_evLog, g_thIo, g_evIo, g_thSamp, g_evSamp, g_evSampReady;
static HANDLE g_thIdle, g_evIdle;
static volatile LONG g_logQuit, g_ioQuit, g_sampQuit, g_thQuit;
static volatile LONG g_ioStage;
static int retainedLogs, idleStoppedLogs;
static void UiLog(const char* fmt, ...) {
    if (std::strstr(fmt, "dependencies retained")) ++retainedLogs;
    if (std::strstr(fmt, "idle thread: stopped")) ++idleStoppedLogs;
}
static void Check(bool ok, const char* label) {
    if (!ok) { std::fprintf(stderr, "FAIL %s (err=%lu)\n", label, GetLastError()); std::exit(1); }
}
''' + join + "\n" + "\n".join(stops.values()) + r'''
struct Work { HANDLE wake, started, blocker; };
static DWORD WINAPI Worker(void* raw) {
    Work* w = (Work*)raw; SetEvent(w->started);
    if (w->blocker) WaitForSingleObject(w->blocker, INFINITE);
    WaitForSingleObject(w->wake, INFINITE); return 0;
}
static HANDLE Start(Work& w) {
    w.started = CreateEventW(NULL, TRUE, FALSE, NULL);
    Check(w.started != NULL, "create started event");
    HANDLE h = CreateThread(NULL, 0, Worker, &w, 0, NULL);
    Check(h != NULL, "create worker");
    Check(WaitForSingleObject(w.started, 2000) == WAIT_OBJECT_0, "worker started");
    return h;
}
static void CloseWork(Work& w) {
    CloseHandle(w.wake); CloseHandle(w.started);
    if (w.blocker) CloseHandle(w.blocker);
}
static void Cycle(HANDLE& thread, HANDLE& ev, const char* label, bool (*stop)()) {
    (void)thread; (void)label;
    Work w = { CreateEventW(NULL, FALSE, FALSE, NULL), NULL, NULL };
    Check(w.wake != NULL, "create cycle wake event"); ev = w.wake;
    thread = Start(w); Check(stop(), "stop cycle");
    Check(thread == NULL && ev == NULL, "successful stop clears owners");
    CloseHandle(w.started);
}
int main() {
    Check(JoinOwned(g_thLog, "null") && g_thLog == NULL, "null owner succeeds");
    HANDLE bad = (HANDLE)(ULONG_PTR)0x12345678;
    Check(!JoinOwned(bad, "invalid") && bad == (HANDLE)(ULONG_PTR)0x12345678,
          "WAIT_FAILED retains exact owner");
    Check(retainedLogs == 1, "WAIT_FAILED records retained dependencies");

    Work blocked = { CreateEventW(NULL, FALSE, FALSE, NULL), NULL,
                      CreateEventW(NULL, TRUE, FALSE, NULL) };
    Check(blocked.wake && blocked.blocker, "create timeout events");
    HANDLE owner = Start(blocked);
    DWORD before = GetTickCount();
    Check(!JoinOwned(owner, "blocked") && owner != NULL, "real timeout retains owner");
    Check(GetTickCount() - before >= 2800, "join used bounded three-second wait");
    DWORD flags = 0;
    Check(GetHandleInformation(owner, &flags), "timed-out thread handle remains valid");
    Check(SetEvent(blocked.wake), "dependent event retained after timeout");
    Check(SetEvent(blocked.blocker), "release isolated worker blocker");
    Check(WaitForSingleObject(owner, 2000) == WAIT_OBJECT_0, "worker exits after release");
    Check(JoinOwned(owner, "released") && owner == NULL, "retry closes exited owner");
    CloseWork(blocked);

    Work idle = { CreateEventW(NULL, FALSE, FALSE, NULL), NULL,
                  CreateEventW(NULL, TRUE, FALSE, NULL) };
    Check(idle.wake && idle.blocker, "create idle timeout events");
    g_evIdle = idle.wake; g_thIdle = Start(idle); LONG stoppedBefore = idleStoppedLogs;
    before = GetTickCount();
    Check(!IdleThreadStop() && GetTickCount() - before >= 2800, "idle stop reports timeout");
    Check(g_thIdle != NULL && g_evIdle == idle.wake, "idle stop retains live dependencies");
    Check(idleStoppedLogs == stoppedBefore, "timeout never claims idle stopped");
    SetEvent(idle.blocker);
    Check(WaitForSingleObject(g_thIdle, 2000) == WAIT_OBJECT_0, "idle worker released");
    Check(IdleThreadStop() && !g_thIdle && !g_evIdle, "idle retry closes owners");
    Check(idleStoppedLogs == stoppedBefore + 1, "idle stop logged only after exit");
    CloseHandle(idle.started); CloseHandle(idle.blocker);

    DWORD baseline = 0, after = 0;
    Check(GetProcessHandleCount(GetCurrentProcess(), &baseline), "read baseline handles");
    for (int i = 0; i < 20; ++i) {
        Cycle(g_thLog, g_evLog, "log", UiLogStop);
        Cycle(g_thIo, g_evIo, "io", IoThreadStop);
        Work w = { CreateEventW(NULL, FALSE, FALSE, NULL), NULL, NULL };
        Check(w.wake != NULL, "create sample wake"); g_evSamp = w.wake;
        g_evSampReady = CreateEventW(NULL, FALSE, FALSE, NULL);
        Check(g_evSampReady != NULL, "create sample ready");
        g_thSamp = Start(w); Check(SampleThreadStop(), "sample stop cycle");
        Check(!g_thSamp && !g_evSamp && !g_evSampReady, "sample owners cleared");
        CloseHandle(w.started);
        Cycle(g_thIdle, g_evIdle, "idle", IdleThreadStop);
    }
    Check(GetProcessHandleCount(GetCurrentProcess(), &after), "read final handles");
    Check(after == baseline, "20 cycles per stop method leak no process handles");
    std::printf("PASS lifecycle checks; handles baseline=%lu final=%lu; timeout/release verified\n",
                (unsigned long)baseline, (unsigned long)after);
}
'''

with tempfile.TemporaryDirectory(prefix="notchmon-lifecycle-") as directory:
    tmp = Path(directory)
    cpp, exe = tmp / "lifecycle.cpp", tmp / "lifecycle.exe"
    cpp.write_text(code, encoding="utf-8")
    subprocess.run(["E:/app/MinGW/bin/g++.exe", "-O2", "-Wall", "-Wextra",
                    "-finput-charset=UTF-8", str(cpp), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=30)
print("PASS source ownership/order assertions")
