"""Test the actual scene observer with a deterministic clock and isolated inputs."""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parent.parent
source = (root / "src/NotchMon.cpp").read_text(encoding="utf-8-sig")


def function(name):
    match = re.search(
        r"(?:static )?(?:int|bool|const char\*|const wchar_t\*|DWORD WINAPI|void)\s+"
        + name + r"\([^;]*?\)\s*\{", source
    )
    assert match, name
    end = match.end()
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[match.start():end]


observer = function("ScenNow")
ledger = function("LedgerThread")
assert len(re.findall(r"\bScenNow\s*\(", source.replace(observer, ""))) == 1
assert re.search(r"^\s*\(void\)ScenNow\(\);", ledger, re.MULTILINE)
assert ledger.index("ScenNow()") < ledger.index("GuardStep(")
for consumer in ("GuardStep", "IoThreadProc", "ScenTag", "ScenNameW"):
    assert not re.search(r"\bScenNow\s*\(", function(consumer)), consumer
tags = re.search(r"static const char\*\s+kScenTag[^;]+;", source).group()
names = re.search(r"static const wchar_t\*\s+kScenName[^;]+;", source).group()
assert '"other"' in tags and '"idle"' not in tags

code = r'''
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
enum { SC_IDLE = 0, SC_OFFICE = 1, SC_HEAVY = 2, SC_N = 3 };
static int g_scen = SC_IDLE;
static volatile LONG g_scenPub, g_scenAt, g_scenValidPub, g_queueAt;
static DWORD g_cpuInstAt, clockNow = 100000;
static double g_cpuEma;
static int queueValue, foregroundClass, coreValue = 8, checks;
static DWORD FakeTick() { return clockNow; }
#define GetTickCount FakeTick
static int AgentQueue() { return queueValue; }
static int FgOfficeClass() { return foregroundClass; }
static bool ParamInt(const char*, int* out) { *out = coreValue; return true; }
static void GuardLog(const wchar_t*, ...) {}
static void Check(bool ok, const char* label) {
    ++checks;
    if (!ok) { std::fprintf(stderr, "FAIL %s (scene=%d valid=%ld tick=%lu)\n",
        label, g_scen, (long)g_scenValidPub, (unsigned long)clockNow); std::exit(1); }
}
''' + names + '\n' + tags + '\n' + '\n'.join(
    function(name) for name in ("ScenView", "ScenValid", "ScenNow", "ScenTag", "ScenNameW")
) + r'''
static int Tick(double cpu, int queue, int fg = 0, DWORD step = 2000) {
    clockNow += step; g_cpuEma = cpu; queueValue = queue; foregroundClass = fg;
    g_cpuInstAt = clockNow; g_queueAt = (LONG)clockNow;
    return ScenNow();
}
static void Reset(int scene = SC_IDLE) {
    clockNow += 10000; g_scenAt = 0; g_cpuInstAt = 0; g_queueAt = 0;
    ScenNow(); // Reset function-local hysteresis through the real invalid-input path.
    g_scen = scene; g_scenPub = scene; g_scenValidPub = 0; coreValue = 8;
}
static void ThreeHeavy() {
    Check(Tick(80, 0) == SC_IDLE, "first heavy observation holds");
    Check(Tick(80, 0) == SC_IDLE, "second heavy observation holds");
    Check(Tick(80, 0) == SC_HEAVY, "third heavy observation enters");
}
int main() {
    Reset(); Check(!ScenValid() && !std::strcmp(ScenTag(), "-"), "startup unknown");
    Check(Tick(30, 0) == SC_IDLE && ScenValid(), "other foreground observed");
    Check(!std::strcmp(ScenTag(), "other"), "other is not idle");
    Check(Tick(30, 0, 1) == SC_OFFICE && !std::strcmp(ScenTag(), "office"), "office classified");
    Check(ScenNameW()[0] != 0, "scene display name available");
    Check(Tick(30, 0, 0) == SC_IDLE, "office to other follows foreground");
    ThreeHeavy();
    Check(Tick(59, 16, 1) == SC_HEAVY, "exit first calm holds");
    Check(Tick(59, 16, 1) == SC_HEAVY, "exit second calm holds");
    Check(Tick(59, 16, 1) == SC_OFFICE, "exit third calm restores foreground");
    Reset();
    for (int i = 0; i < 4; ++i) Check(Tick(70, 24) == SC_IDLE, "strict enter thresholds");
    for (int i = 0; i < 2; ++i) Check(Tick(20, 25) == SC_IDLE, "queue confirmation holds");
    Check(Tick(20, 25) == SC_HEAVY, "queue alone enters heavy");
    for (int i = 0; i < 4; ++i) Check(Tick(60, 16) == SC_HEAVY, "CPU 60 cannot exit");
    for (int i = 0; i < 4; ++i) Check(Tick(59, 17) == SC_HEAVY, "queue above calm cannot exit");
    Check(Tick(59, 16) == SC_HEAVY, "calm resumes first");
    Check(Tick(60, 16) == SC_HEAVY, "boundary breaks calm streak");
    Check(Tick(59, 16) == SC_HEAVY, "new calm streak first");
    Check(Tick(59, 16) == SC_HEAVY, "new calm streak second");
    Check(Tick(59, 16) == SC_IDLE, "new calm streak third");
    for (int invalid = 0; invalid < 5; ++invalid) {
        Reset(); Tick(80, 0); Tick(80, 0);
        clockNow += 2000; g_cpuInstAt = clockNow; g_queueAt = (LONG)clockNow;
        if (invalid == 0) g_cpuInstAt = clockNow - 3000;
        if (invalid == 1) g_queueAt = (LONG)(clockNow - 30000);
        if (invalid == 2) queueValue = -1;
        if (invalid == 3) g_cpuInstAt = 0;
        if (invalid == 4) g_queueAt = 0;
        DWORD lastGood = (DWORD)g_scenAt; ScenNow();
        Check(!ScenValid() && (DWORD)g_scenAt == lastGood, "invalid sample unpublished");
        Check(!std::strcmp(ScenTag(), "-"), "invalid scene tag unknown");
        ThreeHeavy();
    }
    Reset(); Tick(40, 0, 1); Tick(80, 0, 1); Tick(80, 0, 1);
    clockNow += 2000; g_cpuInstAt = clockNow; g_queueAt = (LONG)clockNow;
    g_cpuEma = 40; foregroundClass = -1;
    ScenNow(); Check(!ScenValid() && !std::strcmp(ScenTag(), "-"), "unknown foreground unknown");
    Check(Tick(40, 0, 1) == SC_OFFICE && ScenValid(), "foreground recovers");
    Reset(); Tick(80, 0); Tick(80, 0);
    Check(Tick(80, 0, 0, 5000) == SC_IDLE, "gap cannot complete entry streak");
    Check(Tick(80, 0) == SC_IDLE, "gap restart second");
    Check(Tick(80, 0) == SC_HEAVY, "gap restart third");
    Tick(40, 0); Tick(40, 0);
    Check(Tick(40, 0, 0, 5000) == SC_HEAVY, "gap cannot complete exit streak");
    Check(Tick(40, 0) == SC_HEAVY, "gap calm restart second");
    Check(Tick(40, 0) == SC_IDLE, "gap calm restart third");
    Check(ScenValid(), "last scene valid");
    clockNow += 4999; Check(ScenValid(), "scene just before expiry valid");
    ++clockNow; Check(!ScenValid() && !std::strcmp(ScenTag(), "-"), "scene expires at five seconds");
    Reset(); clockNow = 0xfffffff0u; Tick(40, 0, 1, 0);
    Check(Tick(40, 0, 1) == SC_OFFICE && ScenValid(), "DWORD clock wrap valid");
    Reset(); coreValue = 0;
    Tick(20, 4); Tick(20, 4); Check(Tick(20, 4) == SC_HEAVY, "core lower clamp");
    Reset(); coreValue = 1000;
    Tick(20, 193); Tick(20, 193); Check(Tick(20, 193) == SC_HEAVY, "core upper clamp");
    std::printf("PASS %d scene checks; single observer independent of guard pause\n", checks);
}
'''

with tempfile.TemporaryDirectory(prefix="notchmon-scene-") as directory:
    path = Path(directory)
    cpp, exe = path / "scene.cpp", path / "scene.exe"
    cpp.write_text(code, encoding="utf-8")
    subprocess.run(["E:/app/MinGW/bin/g++.exe", "-O2", "-Wall", "-Wextra",
                    "-finput-charset=UTF-8", str(cpp), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=30)

