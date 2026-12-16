// Isolated protocol regression: the production status mapping is never opened.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
static wchar_t testMap[160];
#define NM_STATUS_MAP testMap
#include "../src/nm_status.h"

static unsigned checks = 0;
static void Check(bool ok, const char* message)
{
    ++checks;
    if (!ok) { fprintf(stderr, "FAIL %s\n", message); exit(1); }
}

static NmStatus Value(unsigned n)
{
    NmStatus v = {};
    v.magic = NM_STATUS_MAGIC; v.ver = NM_STATUS_VER;
    v.upSec = n; v.tick = n + 1; v.uiRunning = 1;
    v.cpu = n + 0.25; v.cpuEma = n + 0.5;
    v.memTotalGB = n + 0.75; v.memUsedGB = n + 1.25; v.availMB = n + 1.5;
    for (unsigned i = 0; i < NM_CORES_MAX; ++i) v.core[i] = n + i + 0.125;
    v.ledAvailMB = n + 2; v.ledCommitMB = n + 3; v.ledPagesIn = -(int64_t)n;
    v.guardState = n % 3; v.scene = n % 3; v.sceneValid = 1;
    v.sceneTick = n + 4; v.cpuTick = n + 5;
    return v;
}

static bool Matches(const NmStatus& v)
{
    unsigned n = v.upSec;
    if (v.tick != n + 1 || v.cpu != n + 0.25 || v.cpuEma != n + 0.5 ||
        v.memTotalGB != n + 0.75 || v.memUsedGB != n + 1.25 || v.availMB != n + 1.5 ||
        v.ledAvailMB != n + 2 || v.ledCommitMB != n + 3 || v.ledPagesIn != -(int64_t)n ||
        v.guardState != n % 3 || v.scene != n % 3 || v.sceneValid != 1 ||
        v.sceneTick != n + 4 || v.cpuTick != n + 5) return false;
    for (unsigned i = 0; i < NM_CORES_MAX; ++i)
        if (v.core[i] != n + i + 0.125) return false;
    return v.magic == NM_STATUS_MAGIC && v.ver == NM_STATUS_VER && !(v.sequence & 1);
}

struct Writer { NmShm* shm; volatile LONG quit; volatile LONG writes; };
static DWORD WINAPI WriteThread(LPVOID argument)
{
    Writer* w = (Writer*)argument;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    unsigned n = 100;
    while (!InterlockedCompareExchange(&w->quit, 0, 0))
    {
        NmStatus v = Value(++n);
        nm_shm_write(w->shm, &v);
        InterlockedIncrement(&w->writes);
        if (!(n % 128)) Sleep(1);
    }
    return 0;
}

int main()
{
    (void)&nm_run_cli; // Header also owns the production CLI; this test does not execute it.
    swprintf_s(testMap, 160, L"Local\\NotchMon_StatusSelftest_%lu_%lu",
               (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
    NmStatus read = {};
    Check(!nm_shm_read(&read), "missing private mapping rejected");
    NmShm shm = nm_shm_create();
    Check(shm.h && shm.p, "private mapping created");
    NmStatus v = Value(7);
    nm_shm_write(&shm, &v);
    Check(nm_shm_read(&read) && Matches(read), "complete snapshot round trip");
    InterlockedIncrement(&shm.p->sequence);
    Check(!nm_shm_read(&read), "in-progress odd sequence rejected");
    InterlockedIncrement(&shm.p->sequence);
    shm.p->ver = NM_STATUS_VER + 1;
    Check(!nm_shm_read(&read), "incompatible schema rejected");
    shm.p->ver = NM_STATUS_VER; shm.p->magic = 0;
    Check(!nm_shm_read(&read), "invalid magic rejected");
    shm.p->magic = NM_STATUS_MAGIC;
    InterlockedExchange(&shm.p->sequence, -2);
    nm_shm_write(&shm, &v);
    Check(nm_shm_read(&read) && read.sequence == 0 && Matches(read), "sequence wrap is valid");

    Writer writer = { &shm, 0, 0 };
    HANDLE thread = CreateThread(NULL, 0, WriteThread, &writer, 0, NULL);
    Check(thread != NULL, "concurrent writer started");
    unsigned successes = 0, rejected = 0, changed = 0, prior = 0;
    DWORD deadline = GetTickCount() + 8000;
    while (successes < 6000 && (LONG)(deadline - GetTickCount()) > 0)
    {
        if (!nm_shm_read(&read)) { ++rejected; continue; }
        Check(Matches(read), "reader never accepts mixed fields");
        ++successes;
        if (read.upSec != prior) { ++changed; prior = read.upSec; }
        if (!(successes % 128)) Sleep(1); // Give the below-normal producer a chance on a busy machine.
    }
    InterlockedExchange(&writer.quit, 1);
    Check(WaitForSingleObject(thread, 3000) == WAIT_OBJECT_0, "writer joins");
    CloseHandle(thread);
    printf("concurrent reads=%u changes=%u writes=%ld rejected=%u\n", successes, changed, (long)writer.writes, rejected);
    Check(successes == 6000 && changed > 2 && writer.writes > 100, "thousands of concurrent coherent reads");

    v = {}; v.uiRunning = 1; v.scene = 2; v.sceneValid = 1;
    v.tick = v.sceneTick = v.cpuTick = GetTickCount();
    Check(nm_scene_valid(&v) && !wcscmp(nm_scene_tag(&v), L"heavy"), "fresh heavy scene");
    Check(nm_fresh(&v, 1000), "fresh snapshot");
    v.scene = 0;
    Check(!wcscmp(nm_scene_tag(&v), L"other"), "other is not idle");
    v.scene = 1;
    Check(!wcscmp(nm_scene_tag(&v), L"office"), "office tag");
    v.scene = 3;
    Check(!nm_scene_valid(&v), "out-of-range scene rejected");
    v.scene = 2; v.sceneValid = 0;
    Check(!nm_scene_valid(&v) && !wcscmp(nm_scene_tag(&v), L"unknown"), "unknown remains unknown");
    v.sceneValid = 1; v.sceneTick = GetTickCount() - 6000;
    Check(!nm_scene_valid(&v), "expired scene rejected");
    v.sceneTick = GetTickCount(); v.cpuTick = GetTickCount() - 4000;
    Check(!nm_scene_valid(&v), "expired CPU invalidates scene");
    v.cpuTick = 0;
    Check(!nm_scene_valid(&v) && nm_age(0) == -1, "missing CPU remains unknown");
    v.cpuTick = GetTickCount(); v.uiRunning = 0;
    Check(!nm_scene_valid(&v), "stopped UI invalidates scene");
    v.uiRunning = 1; v.sceneTick = 0;
    Check(!nm_scene_valid(&v), "missing scene timestamp rejected");

    v.sceneTick = v.cpuTick = GetTickCount(); v.guardState = 2; v.guardOn = 0;
    v.memTotalGB = 16; v.memUsedGB = 12; v.availMB = 4096;
    v.ledPagesIn = -1; v.ledAgeMs = 0xFFFFFFFFu;
    wchar_t json[6144] = L"", text[6144] = L"";
    nm_format_json(&v, 1, NULL, 0, json, 6144);
    Check(wcsstr(json, L"\"scene\":{\"tag\":\"heavy\",\"valid\":true") != NULL, "JSON exposes valid scene");
    Check(wcsstr(json, L"\"cpu_sample_age_ms\":") != NULL, "JSON exposes CPU age");
    Check(wcsstr(json, L"\"state\":\"paused\"") != NULL && wcsstr(json, L"\"on\":false") != NULL, "pause distinct from off");
    Check(wcsstr(json, L"\"pages_in_per_sec\":-1") != NULL, "unknown pages retained");
    Check(wcsstr(json, L"\"top\":[]}") != NULL, "JSON closed without top processes");
    v.tick = GetTickCount() - 6000;
    nm_format_json(&v, 0, NULL, 0, json, 6144);
    Check(wcsstr(json, L"\"source\":\"snapshot_stale\"") != NULL &&
          wcsstr(json, L"\"ui_running\":true") != NULL &&
          wcsstr(json, L"\"snapshot_fresh\":false") != NULL &&
          wcsstr(json, L"\"snapshot_age_ms\":") != NULL,
          "stale snapshot preserves publisher liveness and reports freshness separately");
    nm_format_text(&v, 1, NULL, 0, text, 6144);
    Check(wcsstr(text, L"heavy") != NULL && wcsstr(text, L"暂停") != NULL, "text exposes scene and pause");
    v.sceneValid = 0;
    nm_format_json(&v, 1, NULL, 0, json, 6144);
    Check(wcsstr(json, L"\"tag\":\"unknown\",\"valid\":false") != NULL, "JSON unknown not false activity");
    v.tick = 0;
    Check(!nm_fresh(&v, 1000), "stopped snapshot not fresh");
    v.uiRunning = 0;
    nm_format_json(&v, 0, NULL, 0, json, 6144);
    Check(wcsstr(json, L"\"ui_running\":false") != NULL &&
          wcsstr(json, L"\"snapshot_fresh\":false") != NULL &&
          wcsstr(json, L"\"snapshot_age_ms\":-1") != NULL,
          "stopped publisher is distinct from stale live snapshot");
    UnmapViewOfFile(shm.p); CloseHandle(shm.h);
    Check(!nm_shm_read(&read), "private mapping released");
    printf("PASS %u checks; %u coherent concurrent reads, %u rejected, %u changes, %ld writes\n",
           checks, successes, rejected, changed, (long)writer.writes);
    return 0;
}
