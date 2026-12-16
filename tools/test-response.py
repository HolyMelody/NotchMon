"""Exercise the actual response probe on private Win32 windows and deterministic time."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parent.parent
code = r'''
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include "@HEADER@"
static int checks;
static void Check(bool yes, const char* what) {
    ++checks; if (!yes) { fprintf(stderr, "FAIL %s\n", what); exit(1); }
}
static UINT message = WM_APP + 77;
static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == message) {
        auto r = (NmResponse*)GetWindowLongPtrW(h, GWLP_USERDATA);
        NmResponseAck(*r, (DWORD)w, (DWORD)w + 37); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
int main() {
    NmResponse r; DWORD maximum = 999;
    Check(r.last == -1 && !NmResponseWindow(r, 1000, &maximum) && maximum == 0, "missing is unknown");
    NmResponsePoll(r, NULL, message, 1000); Check(!r.pending, "no window no post");
    WNDCLASSW wc = {}; wc.lpfnWndProc = Proc; wc.lpszClassName = L"NmResponsePrivateTest";
    wc.hInstance = GetModuleHandleW(NULL); Check(RegisterClassW(&wc), "private class");
    HWND h = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0,0,0,0, HWND_MESSAGE, NULL, wc.hInstance, NULL);
    Check(h != NULL, "private message window"); SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)&r);
    NmResponsePoll(r, h, message, 1000); Check(r.pending == 1000, "one request");
    for (DWORD now = 2000; now < 9000; now += 1000) NmResponsePoll(r, h, message, now);
    MSG msg; int n = 0;
    while (PeekMessageW(&msg, h, message, message, PM_REMOVE)) { ++n; DispatchMessageW(&msg); }
    Check(n == 1, "blocked UI does not accumulate requests");
    Check(NmResponsePending(r) == 0 && r.pending == 1000, "acknowledged result is not reported pending before sampler consumes it");
    NmResponsePoll(r, NULL, message, 9000);
    Check(!r.pending && NmResponsePending(r) == 0 && r.last == 37 && r.lastAt == 1037, "ack preserves elapsed not polling delay");
    Check(NmResponseWindow(r, 61036, &maximum) == 1 && maximum == 37, "window before boundary");
    Check(!NmResponseWindow(r, 61037, &maximum), "window expires at 60 seconds");
    for (unsigned i = 0; i < 100; ++i) {
        DWORD t = 100000 + i * 100; r.pending = t; NmResponseAck(r, t, t + i);
        NmResponsePoll(r, NULL, message, t + 100);
    }
    Check(NmResponseWindow(r, 110000, &maximum) == 60 && maximum == 99, "bounded ring 60 results");
    r = NmResponse{}; r.pending = 0xfffffff0; NmResponseAck(r, r.pending, 20);
    NmResponsePoll(r, NULL, message, 30); Check(r.last == 36 && r.lastAt == 20, "tick wrap");
    DestroyWindow(h); r = NmResponse{};
    NmResponsePoll(r, h, message, 100); Check(!r.pending, "failed post clears pending");
    printf("PASS %d response checks; private window, single pending, time window, wrap\n", checks);
}
'''
code = code.replace("@HEADER@", (root / "src/nm_response.h").as_posix())
with tempfile.TemporaryDirectory(prefix="notchmon-response-") as directory:
    tmp = Path(directory)
    cpp, exe = tmp / "response.cpp", tmp / "response.exe"
    cpp.write_text(code, encoding="utf-8")
    subprocess.run(["E:/app/MinGW/bin/g++.exe", "-O2", "-Wall", "-Wextra",
                    "-finput-charset=UTF-8", str(cpp), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=10)
