"""Run the current NoteApply/SetShowMode code against real, offscreen Win32 windows."""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parent.parent
source = (root / "src/NotchMon.cpp").read_text(encoding="utf-8-sig")


def function(name):
    match = re.search(r"static void " + name + r"\([^;]*?\)\s*\{", source)
    assert match, name
    start = match.start()
    depth = 1
    end = match.end()
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


note = function("NoteApply")
mode = function("SetShowMode")
# Guard against reintroducing startup and alias-based visibility bypasses.
remainder = source.replace(note, "")
assert not re.search(r"ShowWindow\s*\(\s*g_note\s*,", remainder)
assert not re.search(r"SetTimer\s*\(\s*g_note\s*,\s*1\s*,", remainder)
note_proc = source[source.index("static LRESULT CALLBACK NoteProc"):]
note_proc = note_proc[:note_proc.index("int WINAPI wWinMain")]
assert not re.search(r"ShowWindow\s*\(\s*h\s*,\s*SW_SHOW", note_proc)

code = r'''
#include <windows.h>
#include <cstdio>
#include <cstdlib>
static HWND g_note, g_tb;
static int g_showMode, g_posX = -32000, g_w = 1, g_h = 1;
static bool g_visible = true, g_autoHidden, pressure, enforce;
static wchar_t P_INI[1] = L"";
static void Check(bool ok) { if (!ok) { puts("FAIL visibility invariant"); exit(1); } }
static bool CpuPressed() { return pressure; }
static void UiLog(const char*, ...) {}
static BOOL CheckedShow(HWND h, int command) {
    BOOL result = ::ShowWindow(h, command);
    if (enforce) Check(!(IsWindowVisible(g_note) && IsWindowVisible(g_tb)));
    return result;
}
#define ShowWindow CheckedShow
static void TbHide() { ShowWindow(g_tb, SW_HIDE); }
static void TbShow() { ShowWindow(g_tb, SW_SHOWNOACTIVATE); }
''' + note + "\n" + mode + r'''
int main() {
    g_note = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"NM test note",
        WS_POPUP, -32000, -32000, 1, 1, NULL, NULL, GetModuleHandleW(NULL), NULL);
    g_tb = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"NM test taskbar",
        WS_POPUP, -32000, -32000, 1, 1, NULL, NULL, GetModuleHandleW(NULL), NULL);
    Check(g_note && g_tb);
    int states = 0, transitions = 0;
    for (int m=0; m<3; ++m) for (int visible=0; visible<2; ++visible)
    for (int hidden=0; hidden<2; ++hidden) for (int pressed=0; pressed<2; ++pressed)
    for (int shown=0; shown<2; ++shown) {
        g_showMode=m; g_visible=visible; g_autoHidden=hidden; pressure=pressed;
        ShowWindow(g_note, shown ? SW_SHOWNOACTIVATE : SW_HIDE);
        NoteApply();
        bool want = m==0 && visible && !hidden;
        Check(!!IsWindowVisible(g_note) == (want && (shown || !pressed)));
        ++states;
    }
    for (int from=0; from<3; ++from) for (int to=0; to<3; ++to)
    for (int pressed=0; pressed<2; ++pressed) {
        enforce=false;
        ShowWindow(g_note, from==0 ? SW_SHOWNOACTIVATE : SW_HIDE);
        ShowWindow(g_tb, from==1 ? SW_SHOWNOACTIVATE : SW_HIDE);
        pressure=pressed; g_showMode=from;
        enforce=true;
        SetShowMode(to, false);
        Check(!(IsWindowVisible(g_note) && IsWindowVisible(g_tb)));
        Check(!!IsWindowVisible(g_tb) == (to==1));
        Check(to==0 || !IsWindowVisible(g_note));
        ++transitions;
    }
    KillTimer(g_note, 1);
    DestroyWindow(g_note); DestroyWindow(g_tb);
    printf("PASS: %d states, %d mode transitions; no transient double display\n", states, transitions);
}
'''
with tempfile.TemporaryDirectory(prefix="notchmon-visibility-") as directory:
    path = Path(directory)
    cpp = path / "visibility.cpp"
    exe = path / "visibility.exe"
    cpp.write_text(code, encoding="utf-8")
    subprocess.run(["E:/app/MinGW/bin/g++.exe", "-O2", "-Wall", "-Wextra",
                    "-finput-charset=UTF-8", str(cpp), "-o", str(exe), "-luser32"], check=True)
    subprocess.run([str(exe)], check=True, timeout=30)
