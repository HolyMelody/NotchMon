#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <cstdint>

// External, read-only observer. No input injection and no product-data access.
struct Record { LARGE_INTEGER qpc; DWORD event; HWND hwnd; DWORD pid, objectId, childId; LONG x, y; };
static constexpr size_t kCapacity = 4096;
static Record g_records[kCapacity];
static size_t g_head = 0, g_tail = 0;
static uint64_t g_dropped = 0;
static DWORD g_threadId = 0;
static LARGE_INTEGER g_frequency{};
static HHOOK g_mouseHook = nullptr;
static HWINEVENTHOOK g_foregroundHook = nullptr, g_showHook = nullptr;
static volatile LONG g_stop = 0;
static volatile LONG g_floodEnd = 0;
static DWORD g_floodStopAfterMs = 0;
static int g_exitCode = 0;
static HANDLE g_output = INVALID_HANDLE_VALUE;

// Fixture only: keep the thread queue continuously replenished so the main loop must
// still honour its deadline (and, when g_floodStopAfterMs > 0, the stop flag).
static DWORD WINAPI FloodProc(void*) {
    const ULONGLONG start=GetTickCount64();
    while (!InterlockedCompareExchange(&g_floodEnd,0,0)) {
        PostThreadMessageW(g_threadId,WM_USER+1,0,0);
        if (g_floodStopAfterMs && GetTickCount64()-start>=g_floodStopAfterMs) { InterlockedExchange(&g_stop,1); break; }
        if (g_stop) break;
        Sleep(0);
    }
    return 0;
}

static const char* EventName(DWORD e) {
    switch (e) {
    case WM_LBUTTONDOWN: return "mouse_down";
    case WM_LBUTTONUP: return "mouse_up";
    case EVENT_SYSTEM_FOREGROUND: return "foreground";
    case EVENT_OBJECT_SHOW: return "object_show";
    case 0xFFFFFFFF: return "queue_overflow";
    case 0xFFFFFFFE: return "wm_null_ok";
    case 0xFFFFFFFD: return "wm_null_timeout";
    default: return "other";
    }
}
static void Enqueue(DWORD event, HWND hwnd, DWORD pid, DWORD obj=0, DWORD child=0, LONG x=0, LONG y=0) {
    LARGE_INTEGER qpc{}; QueryPerformanceCounter(&qpc);
    const size_t next = (g_head + 1) % kCapacity;
    if (next == g_tail) { ++g_dropped; return; }
    g_records[g_head] = {qpc,event,hwnd,pid,obj,child,x,y}; g_head = next;
}
static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG obj, LONG child, DWORD, DWORD) {
    DWORD pid=0; if (hwnd) GetWindowThreadProcessId(hwnd,&pid);
    Enqueue(event,hwnd,pid,static_cast<DWORD>(obj),static_cast<DWORD>(child));
}
static LRESULT CALLBACK MouseProc(int code, WPARAM message, LPARAM data) {
    if (code==HC_ACTION && (message==WM_LBUTTONDOWN || message==WM_LBUTTONUP)) {
        const auto* m=reinterpret_cast<const MSLLHOOKSTRUCT*>(data);
        HWND hwnd=WindowFromPoint(m->pt); DWORD pid=0;
        if (hwnd) GetWindowThreadProcessId(hwnd,&pid);
        Enqueue(static_cast<DWORD>(message),hwnd,pid,0,0,m->pt.x,m->pt.y);
    }
    return CallNextHookEx(g_mouseHook,code,message,data);
}
static BOOL WINAPI ConsoleHandler(DWORD signal) {
    if (signal==CTRL_C_EVENT || signal==CTRL_BREAK_EVENT || signal==CTRL_CLOSE_EVENT) {
        InterlockedExchange(&g_stop,1); if (g_threadId) PostThreadMessageW(g_threadId,WM_QUIT,0,0); return TRUE;
    }
    return FALSE;
}
static bool WriteRecord(const Record& r) {
    char line[256];
    const int n=std::snprintf(line,sizeof(line),"%lld,%s,0x%p,%lu,%lu,%lu,%ld,%ld\r\n",
        static_cast<long long>(r.qpc.QuadPart),EventName(r.event),r.hwnd,
        static_cast<unsigned long>(r.pid),static_cast<unsigned long>(r.objectId),
        static_cast<unsigned long>(r.childId),static_cast<long>(r.x),static_cast<long>(r.y));
    if (n<=0 || n>=static_cast<int>(sizeof(line))) return false;
    DWORD written=0; return WriteFile(g_output,line,static_cast<DWORD>(n),&written,nullptr) && written==static_cast<DWORD>(n);
}
static void Drain() {
    while (g_tail!=g_head) { const Record r=g_records[g_tail]; g_tail=(g_tail+1)%kCapacity; if (!WriteRecord(r)) { g_exitCode=6; InterlockedExchange(&g_stop,1); } }
}
static void Usage() {
    std::fwprintf(stderr,L"Usage: response-a2-observe.exe --out <new-csv-path> [--duration-ms 1..10000] [--probe-ms 0..1000] [--fixture-overflow]\n"
        L"       [--fixture-fault short-header|short-header-close-fail] [--fixture-flood] [--fixture-flood-stop-ms 1..10000]\n"
        L"Output must be in an isolated data directory and must not already exist.\n"
        L"WM_NULL probing is disabled by default; it is a message-pump proxy only.\n"
        L"Fixture flags simulate failure paths or local message load; they never inject input.\n");
}
int wmain(int argc,wchar_t** argv) {
    const wchar_t* outputPath=nullptr; DWORD probeMs=0, durationMs=10000; bool fixture=false, flood=false; int fault=0;
    for (int i=1;i<argc;++i) {
        if (std::wcscmp(argv[i],L"--out")==0 && i+1<argc) outputPath=argv[++i];
        else if (std::wcscmp(argv[i],L"--fixture-overflow")==0) fixture=true;
        else if (std::wcscmp(argv[i],L"--fixture-flood")==0) flood=true;
        else if (std::wcscmp(argv[i],L"--fixture-fault")==0 && i+1<argc) {
            const wchar_t* v=argv[++i];
            if (std::wcscmp(v,L"short-header")==0) fault=1;
            else if (std::wcscmp(v,L"short-header-close-fail")==0) fault=2;
            else { Usage(); return 2; }
        }
        else if (std::wcscmp(argv[i],L"--fixture-flood-stop-ms")==0 && i+1<argc) {
            wchar_t* end=nullptr; const unsigned long n=std::wcstoul(argv[++i],&end,10);
            if (!end || end==argv[i] || *end || n<1 || n>10000) { Usage(); return 2; }
            flood=true; g_floodStopAfterMs=static_cast<DWORD>(n);
        }
        else if (std::wcscmp(argv[i],L"--duration-ms")==0 && i+1<argc) {
            wchar_t* end=nullptr; const unsigned long n=std::wcstoul(argv[++i],&end,10);
            if (!end || end==argv[i] || *end || n<1 || n>10000) { Usage(); return 2; } durationMs=static_cast<DWORD>(n);
        }
        else if (std::wcscmp(argv[i],L"--probe-ms")==0 && i+1<argc) {
            wchar_t* end=nullptr; const unsigned long n=std::wcstoul(argv[++i],&end,10);
            if (!end || end==argv[i] || *end || n>1000) { Usage(); return 2; } probeMs=static_cast<DWORD>(n);
        } else { Usage(); return 2; }
    }
    if (!outputPath) { Usage(); return 2; }
    g_output=CreateFileW(outputPath,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (g_output==INVALID_HANDLE_VALUE) { std::fwprintf(stderr,L"Cannot create output; use a new isolated path, error=%lu\n",GetLastError()); return 3; }
    QueryPerformanceFrequency(&g_frequency);
    if (fault) {
        // Fixture: simulate a short header write. fault 1 closes the real handle cleanly (exit 4);
        // fault 2 additionally simulates a failing close (exit 6). The handle is really closed.
        const BOOL closed=CloseHandle(g_output); g_output=INVALID_HANDLE_VALUE;
        return (fault==2 || !closed) ? 6 : 4;
    }
    const char header[]="qpc_callback_delivery_ticks,event,hwnd,pid,object_id,child_id,x,y\r\n"; DWORD written=0;
    if (!WriteFile(g_output,header,sizeof(header)-1,&written,nullptr) || written!=sizeof(header)-1) {
        return CloseHandle(g_output) ? 4 : 6;
    }
    g_threadId=GetCurrentThreadId(); SetConsoleCtrlHandler(ConsoleHandler,TRUE);
    MSG message{}; PeekMessageW(&message,nullptr,WM_USER,WM_USER,PM_NOREMOVE);
    HANDLE floodThread=nullptr;
    if (flood) {
        // Fixture only: no input injection; a local thread only posts WM_USER+1 to this thread.
        floodThread=CreateThread(nullptr,0,FloodProc,nullptr,0,nullptr);
        if (!floodThread) { std::fwprintf(stderr,L"Flood fixture thread failed, error=%lu\n",GetLastError()); g_exitCode=5; InterlockedExchange(&g_stop,1); }
    }
    if (!fixture) {
    g_mouseHook=SetWindowsHookExW(WH_MOUSE_LL,MouseProc,GetModuleHandleW(nullptr),0);
    g_foregroundHook=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,WinEventProc,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
    g_showHook=SetWinEventHook(EVENT_OBJECT_SHOW,EVENT_OBJECT_SHOW,nullptr,WinEventProc,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
    if (!g_mouseHook || !g_foregroundHook || !g_showHook) { std::fwprintf(stderr,L"Hook setup failed, error=%lu\n",GetLastError()); g_exitCode=5; InterlockedExchange(&g_stop,1); }
    } else {
        // In-memory records only: no hooks, external messages, or input injection.
        for (size_t i=0;i<kCapacity+6;++i) Enqueue(0,nullptr,0);
        InterlockedExchange(&g_stop,1);
    }
    std::fwprintf(stdout,L"QPC frequency=%lld ticks/s; Ctrl+C stops. Output: %ls\n",static_cast<long long>(g_frequency.QuadPart),outputPath);
    LARGE_INTEGER nextProbe{}; QueryPerformanceCounter(&nextProbe);
    const ULONGLONG deadline=GetTickCount64()+durationMs;
    while (!g_stop) {
        if (GetTickCount64()>=deadline) break;
        while (!g_stop && GetTickCount64()<deadline && PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) {
            // PeekMessage can deliver callbacks before returning; recheck before dispatch.
            if (message.message==WM_QUIT) InterlockedExchange(&g_stop,1);
            if (g_stop || GetTickCount64()>=deadline) break;
            TranslateMessage(&message); DispatchMessageW(&message);
        }
        Drain();
        if (g_stop || GetTickCount64()>=deadline) break;
        if (probeMs) {
            LARGE_INTEGER now{}; QueryPerformanceCounter(&now); const LONGLONG interval=g_frequency.QuadPart*probeMs/1000;
            if (now.QuadPart>=nextProbe.QuadPart) {
                HWND hwnd=GetForegroundWindow(); DWORD pid=0; if (hwnd) GetWindowThreadProcessId(hwnd,&pid);
                DWORD_PTR result=0; const LONGLONG start=now.QuadPart;
                const LRESULT ok=hwnd ? SendMessageTimeoutW(hwnd,WM_NULL,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,50,&result) : 0;
                LARGE_INTEGER end{}; QueryPerformanceCounter(&end);
                Enqueue(ok?0xFFFFFFFE:0xFFFFFFFD,hwnd,pid,static_cast<DWORD>(end.QuadPart-start)); nextProbe.QuadPart=end.QuadPart+interval;
            }
        }
        MsgWaitForMultipleObjects(0,nullptr,FALSE,20,QS_ALLINPUT);
    }
    Drain();
    InterlockedExchange(&g_floodEnd,1);
    if (floodThread) { WaitForSingleObject(floodThread,1000); CloseHandle(floodThread); }
    { Record r{}; QueryPerformanceCounter(&r.qpc); r.event=0xFFFFFFFF; r.objectId=static_cast<DWORD>(g_dropped); if (!WriteRecord(r)) g_exitCode=6; }
    if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);
    if (g_foregroundHook) UnhookWinEvent(g_foregroundHook);
    if (g_showHook) UnhookWinEvent(g_showHook);
    if (!FlushFileBuffers(g_output)) g_exitCode=6;
    if (!CloseHandle(g_output)) g_exitCode=6;
    return g_exitCode;
}
