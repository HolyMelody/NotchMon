"""Exercise the real status header against a private, temporary named mapping."""
from pathlib import Path
import json
import subprocess
import tempfile
import uuid

root = Path(__file__).resolve().parent.parent
mapping = "Local\\NotchMon_Status_test_" + uuid.uuid4().hex
header = (root / "src/nm_status.h").as_posix()
code = r'''
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
static DWORD clockNow = 100000;
static DWORD FakeTick() { return clockNow; }
#define GetTickCount FakeTick
#define NM_STATUS_MAP L"@MAP@"
#include "@HEADER@"
static int checks;
static void Check(bool ok, const char* label) {
    ++checks;
    if (!ok) { fprintf(stderr, "FAIL %s\n", label); exit(1); }
}
static NmStatus Fresh(unsigned scene = 1) {
    NmStatus s = {};
    s.magic = NM_STATUS_MAGIC; s.ver = NM_STATUS_VER;
    s.tick = s.cpuTick = s.sceneTick = clockNow; s.uiRunning = 1;
    s.scene = scene; s.sceneValid = 1; s.guardState = 2;
    s.memTotalGB = 16; s.memUsedGB = 14; s.availMB = 2048;
    s.ledPagesIn = -1; s.ledAgeMs = 0xFFFFFFFFu;
    return s;
}
static void Json(const char* label, NmStatus s, int fresh = 1) {
    wchar_t out[6144] = L"";
    NmProc processes[5] = {};
    for (int i = 0; i < 5; ++i) {
        wcscpy_s(processes[i].name, 48, L"example.exe");
        processes[i].pid = 10 + i; processes[i].wsMB = 1024 + i;
    }
    nm_format_json(&s, fresh, processes, 5, out, 6144);
    char utf8[24576];
    Check(WideCharToMultiByte(CP_UTF8, 0, out, -1, utf8, sizeof(utf8), NULL, NULL) > 0, "JSON UTF-8 conversion");
    printf("%s\t%s", label, utf8);
}
struct WriterInput { NmShm shm; volatile LONG stop; };
static DWORD WINAPI Writer(LPVOID input) {
    WriterInput* in = (WriterInput*)input;
    unsigned i = 1;
    while (!InterlockedCompareExchange(&in->stop, 0, 0)) {
        NmStatus s = Fresh();
        s.cpu = (double)i; s.ledAvailMB = (uint64_t)i + 1000;
        s.core[0] = (double)i + 7;
        nm_shm_write(&in->shm, &s);
        if (++i >= 1000000) i = 1;
        if (!(i % 64)) SwitchToThread();
    }
    return 0;
}
int main() {
    // Keeping this reference also verifies the CLI compiles with the same header.
    (void)&nm_run_cli;
    NmShm shm = nm_shm_create();
    Check(shm.h && shm.p, "private mapping create");
    NmStatus s = Fresh(), got = {};
    s.cpu = 1; s.ledAvailMB = 1001; s.core[0] = 8;
    nm_shm_write(&shm, &s);
    Check(nm_shm_read(&got) == 1 && got.cpu == 1 && !(got.sequence & 1), "published snapshot readable");
    InterlockedIncrement(&shm.p->sequence);
    Check(nm_shm_read(&got) == 0, "odd sequence rejected without spinning");
    InterlockedIncrement(&shm.p->sequence);
    shm.p->ver = NM_STATUS_VER + 1;
    Check(nm_shm_read(&got) == 0, "wrong schema rejected");
    nm_shm_write(&shm, &s);
    WriterInput input = {shm, 0};
    HANDLE writer = CreateThread(NULL, 0, Writer, &input, 0, NULL);
    Check(writer != NULL, "writer thread create");
    int accepted = 0, retryRejected = 0;
    for (int i = 0; i < 10000; ++i) {
        if (!nm_shm_read(&got)) { ++retryRejected; continue; }
        Check(got.ledAvailMB == (uint64_t)got.cpu + 1000 && got.core[0] == got.cpu + 7, "concurrent snapshot is one publication");
        ++accepted;
    }
    InterlockedExchange(&input.stop, 1);
    Check(WaitForSingleObject(writer, 3000) == WAIT_OBJECT_0, "writer exits");
    CloseHandle(writer);
    Check(accepted > 0, "concurrent reader accepted snapshots");
    printf("CONCURRENCY accepted=%d retry_rejected=%d\n", accepted, retryRejected);
    for (unsigned scene = 0; scene < 3; ++scene) {
        s = Fresh(scene);
        Check(nm_scene_valid(&s), "fresh scene valid");
        const wchar_t* tags[] = {L"other", L"office", L"heavy"};
        Check(!wcscmp(nm_scene_tag(&s), tags[scene]), "fresh scene correct tag");
        wchar_t text[6144] = L"";
        nm_format_text(&s, 1, NULL, 0, text, 6144);
        Check(wcsstr(text, tags[scene]) && wcsstr(text, L"暂停"), "text preserves scene and pause");
        Json(scene == 0 ? "other" : scene == 1 ? "office" : "heavy", s);
    }
    s = Fresh(); s.cpuTick = clockNow - 3000;
    Check(!nm_scene_valid(&s) && !wcscmp(nm_scene_tag(&s), L"unknown"), "stale CPU invalidates scene at boundary");
    Json("cpu_stale", s);
    s = Fresh(); s.sceneTick = clockNow - 5000;
    Check(!nm_scene_valid(&s), "stale scene invalid at boundary");
    Json("scene_stale", s);
    s = Fresh(); s.sceneValid = 0; Json("invalid", s);
    s = Fresh(); s.scene = 99; Json("bad_scene", s);
    s = Fresh(); s.sceneTick = s.cpuTick = 0; Json("missing", s);
    s = Fresh(); s.tick = clockNow - 6000;
    Check(s.uiRunning && !nm_fresh(&s, 5000), "stale snapshot remains published but is not fresh");
    Json("snapshot_stale", s, 0);
    s = Fresh(); s.ledAgeMs = 100; s.tick = clockNow - 800;
    s.queue = 7; s.queueTick = clockNow - 500;
    s.uiResponseMs = 250; s.uiResponseTick = clockNow - 1200;
    s.uiPendingTick = clockNow - 600; s.uiResponseN = 4; s.uiResponseMax = 250;
    s.samplerTick = clockNow - 900; s.samplerWorkMs = 17;
    Check(nm_ledger_age(&s) == 900, "ledger age advances since publication");
    Json("response", s);
    s.queueTick = clockNow - 30000; s.uiResponseTick = clockNow - 5000;
    Json("response_stale", s);
    s = Fresh(); s.tick = clockNow - 0x80000000u;
    Check(!nm_fresh(&s, 5000), "long uptime delta is not signed fresh");
    s = {}; nm_shm_write(&shm, &s);
    Check(nm_shm_read(&got) && !got.uiRunning && !got.tick && !nm_fresh(&got, 5000), "stopped publication clears liveness");
    Json("stopped", got, 0);
    UnmapViewOfFile(shm.p); CloseHandle(shm.h);
    Check(nm_shm_read(&got) == 0, "private mapping released");
    printf("PASS %d status checks\n", checks);
}
'''
code = code.replace("@MAP@", mapping.replace("\\", "\\\\")).replace("@HEADER@", header)
with tempfile.TemporaryDirectory(prefix="notchmon-status-") as directory:
    temporary = Path(directory)
    cpp, exe = temporary / "status.cpp", temporary / "status.exe"
    cpp.write_text(code, encoding="utf-8")
    subprocess.run(["E:/app/MinGW/bin/g++.exe", "-O2", "-Wall", "-Wextra",
                    "-finput-charset=UTF-8", str(cpp), "-o", str(exe),
                    "-lpsapi", "-ladvapi32"], check=True)
    result = subprocess.run([str(exe)], check=True, capture_output=True, encoding="utf-8", timeout=30)
    documents = {}
    for line in result.stdout.splitlines():
        if "\t" in line:
            label, payload = line.split("\t", 1)
            documents[label] = json.loads(payload)
        else:
            print(line)
    assert len(documents) == 12, documents.keys()
    for label in ("other", "office", "heavy"):
        value = documents[label]
        assert value["scene"]["tag"] == label and value["scene"]["valid"] is True
        assert value["guard"]["state"] == "paused" and value["guard"]["on"] is False
        assert value["ui_running"] is True and value["snapshot_fresh"] is True
        assert value["ledger"]["pages_in_per_sec"] == -1
        assert len(value["top"]) == 5
    for label in ("cpu_stale", "scene_stale", "invalid", "bad_scene", "missing", "stopped"):
        assert documents[label]["scene"]["tag"] == "unknown"
        assert documents[label]["scene"]["valid"] is False
    assert documents["missing"]["cpu_sample_age_ms"] == -1
    assert documents["snapshot_stale"]["source"] == "snapshot_stale"
    assert documents["snapshot_stale"]["ui_running"] is True
    assert documents["snapshot_stale"]["snapshot_fresh"] is False
    assert documents["snapshot_stale"]["snapshot_age_ms"] == 6000
    assert documents["stopped"]["source"] == "self"
    assert documents["stopped"]["ui_running"] is False
    assert documents["stopped"]["snapshot_fresh"] is False
    assert documents["stopped"]["snapshot_age_ms"] == -1
    v = documents["response"]
    assert v["ledger"]["ok"] and v["ledger"]["age_ms"] == 900
    assert v["queue"] == {"value": 7, "valid": True, "age_ms": 500}
    assert v["self_response"] == {"last_ms": 250, "valid": True, "age_ms": 1200,
        "pending_age_ms": 600, "window_ms": 60000, "count": 4, "max_ms": 250}
    assert v["sampler"] == {"last_work_ms": 17, "age_ms": 900, "taskbar_deferred": 0, "budget_cut": 0}
    assert not documents["response_stale"]["queue"]["valid"]
    assert documents["response_stale"]["queue"]["value"] == -1
    assert not documents["response_stale"]["self_response"]["valid"]
    assert documents["stopped"]["self_response"]["last_ms"] == -1
    assert documents["stopped"]["self_response"]["max_ms"] == -1
    print("PASS 12 JSON cases parsed; freshness, response, pause, unknown and publication verified")
