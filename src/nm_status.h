// nm_status.h —— NotchMon 状态快照（单一取数口径）
//
// 设计要点（改了会破一致性，别随手改）：
//   1. 采样线程每秒把已算好的值写进命名共享内存 Local\NotchMon_Status_v4，
//      外部工具（nm.exe、NotchMon.exe /status）只读这份快照，亚毫秒返回，也不扰动界面。
//   2. 界面没在跑时，读不到快照，退化为“现采”：CPU 用两次 GetSystemTimes 间隔 700ms 算，
//      内存直接 GlobalMemoryStatusEx，温度读 NotchMonSens.exe 的共享内存（MSR 主路）。
//      温度拿不到就写 temp_ok=false，绝不填 0 冒充。
//   3. 同一份结构、同一套格式化函数给两个入口用，口径不会漂。
#pragma once

#include <windows.h>
#include <psapi.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stddef.h>

#define NM_VER_STR      L"5.10.23"
#ifndef NM_STATUS_MAP
#define NM_STATUS_MAP   L"Local\\NotchMon_Status_v4"
#endif
#define NM_STATUS_MAGIC 0x4E4D5331u    // 'NMS1'
#define NM_STATUS_VER   4u             // 4 = 场景/CPU时间戳 + 一致性发布；独立映射避免旧布局复用
#define NM_CORES_MAX    16
#define NM_SENS_MAP     L"Local\\NotchMonSens_v1"
#define NM_SENS_MAGIC   0x4D4D5331u    // 'MMS1'

typedef struct NmStatus
{
    uint32_t magic, ver;
    uint32_t tick;        // 写快照那一刻的 GetTickCount；0 = 界面已退出
    uint32_t upSec;       // 界面进程已运行秒数
    uint32_t elevated, showMode, guardOn, hwOn, sensValid, hwNCore, uiRunning;

    double   cpu;         // 瞬时（上 1 秒区间）
    double   cpuEma;      // 条上显示的那个（3 秒 EMA）
    double   memTotalGB, memUsedGB, availMB;
    double   tempPkg, tempSens;     // 0 = 该路没有
    double   core[NM_CORES_MAX];

    uint64_t ledAvailMB, ledStandbyMB, ledFreeZeroMB, ledCommitMB, ledCommitLimitMB, ledNonpagedMB, ledPagedMB;
    int64_t  ledPagesIn;            // -1 = 未知（首拍或间隔不足 2 秒）
    uint32_t ledAgeMs;
    uint64_t cfgAvailMB, cfgStandbyMB, cfgCooldownS;
    int64_t  cfgPagesIn;

    // 资源账：GDI/USER 句柄数（GetGuiResources）。看的是趋势不是瞬时值：
    // 长跑一小时还在涨，说明某处画完没释放，是最容易“越用越卡”的那类 bug。
    uint32_t gdiObj, userObj;
    uint32_t guardState;  // 0=关闭，1=开启，2=安全暂停；guardOn 保持兼容布尔值
    uint32_t scene, sceneValid, sceneTick, cpuTick;
    int32_t queue, uiResponseMs;
    uint32_t queueTick, uiResponseTick, uiPendingTick, uiResponseN, uiResponseMax;
    uint32_t samplerTick, samplerWorkMs;
    uint32_t sensErrCode;        // 0=ok；1 dll；2 exports；3 open；4 blob missing；5 blob bad；6 load rc；7 read fail
    char     sensErrReason[64];
    uint32_t tbDeferred;         // 压力下任务栏可见性检查被推迟（显式降级态）
    uint32_t sampCut;            // 采样预算截断次数（保留上一拍好值）
    LONG sequence; // 单写者：奇数=正在写；必须放末尾，读者校验前后序号
} NmStatus;

typedef struct NmProc { wchar_t name[48]; DWORD wsMB; DWORD pid; } NmProc;

// ---------------- 共享内存 ----------------
typedef struct NmShm { HANDLE h; NmStatus* p; } NmShm;

static inline void nm_shm_write(NmShm* shm, const NmStatus* value)
{
    InterlockedIncrement(&shm->p->sequence);
    memcpy(shm->p, value, offsetof(NmStatus, sequence));
    shm->p->magic = NM_STATUS_MAGIC; shm->p->ver = NM_STATUS_VER;
    MemoryBarrier();
    InterlockedIncrement(&shm->p->sequence);
}

static NmShm nm_shm_create(void)
{
    NmShm s; s.h = NULL; s.p = NULL;
    HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                  0, (DWORD)sizeof(NmStatus), NM_STATUS_MAP);
    if (!h) return s;
    void* p = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(NmStatus));
    if (!p) { CloseHandle(h); return s; }
    s.h = h; s.p = (NmStatus*)p;
    if (s.p->magic != NM_STATUS_MAGIC)
    {
        ZeroMemory(s.p, sizeof(NmStatus));
        s.p->magic = NM_STATUS_MAGIC;
        s.p->ver = NM_STATUS_VER;
    }
    return s;
}

// 1 = 读到快照（可能已过期，用 tick 判新鲜）；0 = 没有这个映射
static int nm_shm_read(NmStatus* out)
{
    HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, NM_STATUS_MAP);
    if (!h) return 0;
    void* p = MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(NmStatus));
    if (!p) { CloseHandle(h); return 0; }
    NmStatus t = {};
    bool coherent = false;
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        LONG before = ((volatile NmStatus*)p)->sequence;
        if (before & 1) continue;
        MemoryBarrier();
        memcpy(&t, p, sizeof(t));
        MemoryBarrier();
        if (before == ((volatile NmStatus*)p)->sequence) { coherent = true; break; }
    }
    UnmapViewOfFile(p);
    CloseHandle(h);
    if (!coherent || t.magic != NM_STATUS_MAGIC || t.ver != NM_STATUS_VER) return 0;
    *out = t;
    return 1;
}

static int nm_fresh(const NmStatus* s, int maxAgeMs)
{
    if (!s->tick) return 0;
    return (DWORD)(GetTickCount() - s->tick) <= (DWORD)maxAgeMs;
}

static inline long long nm_age(uint32_t tick) { return tick ? (long long)(DWORD)(GetTickCount() - tick) : -1LL; }
static inline long long nm_ledger_age(const NmStatus* s)
{
    return s->ledAgeMs == 0xFFFFFFFFu || !s->tick ? -1LL : (long long)s->ledAgeMs + nm_age(s->tick);
}
static inline int nm_scene_valid(const NmStatus* s)
{
    return s->uiRunning && s->sceneValid && s->scene < 3 && s->sceneTick &&
        nm_age(s->sceneTick) < 5000 && s->cpuTick && nm_age(s->cpuTick) < 3000;
}
static inline const wchar_t* nm_scene_tag(const NmStatus* s)
{
    static const wchar_t* tags[] = { L"other", L"office", L"heavy" };
    return nm_scene_valid(s) ? tags[s->scene] : L"unknown";
}

// 温度读不到时的人话原因（对应传感器 errCode）；拿不到传感器映射时回落“无”
static inline const wchar_t* nm_sens_reason(uint32_t code)
{
    switch (code)
    {
    case 1: return L"温度驱动库加载失败";
    case 2: return L"温度驱动导出缺失";
    case 3: return L"温度驱动打开失败";
    case 4: return L"MSR 固件缺失";
    case 5: return L"MSR 固件损坏";
    case 6: return L"固件加载失败";
    case 7: return L"MSR 读取出错";
    default: return L"无";
    }
}

// ---------------- 温度：Sens 主路（MSR）读不到才认“没有” ----------------
typedef struct NmSens { double tempC; double freqMHz; uint32_t valid, stamp, magic, errCode; char errReason[64]; } NmSens;

static double nm_sens_temp(uint32_t* errCode, char* errReason, size_t reasonCap)
{
    if (errCode) *errCode = 0;
    if (errReason && reasonCap) errReason[0] = 0;
    HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, NM_SENS_MAP);
    if (!h) return 0.0;
    void* p = MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(NmSens));
    if (!p) { CloseHandle(h); return 0.0; }
    NmSens s;
    memcpy(&s, p, sizeof(s));
    UnmapViewOfFile(p);
    CloseHandle(h);
    if (s.magic != NM_SENS_MAGIC) return 0.0;
    if (errCode) *errCode = s.errCode;
    if (errReason && reasonCap)
    {
        size_t n = strnlen(s.errReason, sizeof(s.errReason));
        if (n >= reasonCap) n = reasonCap - 1;
        memcpy(errReason, s.errReason, n);
        errReason[n] = 0;
    }
    if (s.valid != 1) return 0.0;
    if (s.tempC <= 1.0 || s.tempC >= 125.0) return 0.0;
    return s.tempC;
}

// ---------------- 降级现采（界面没在跑时） ----------------
static int nm_running_elevated(void)
{
    HANDLE tok = NULL;
    int r = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok))
    {
        TOKEN_ELEVATION te; DWORD n = 0;
        if (GetTokenInformation(tok, TokenElevation, &te, sizeof(te), &n)) r = te.TokenIsElevated ? 1 : 0;
        CloseHandle(tok);
    }
    return r;
}

static void nm_collect_self(NmStatus* s)
{
    ZeroMemory(s, sizeof(*s));
    s->magic = NM_STATUS_MAGIC;
    s->ver = NM_STATUS_VER;
    s->tick = GetTickCount();
    s->uiRunning = 0;
    s->elevated = (uint32_t)nm_running_elevated();

    {   // CPU：两次采样之间隔 700ms，跟条上“每秒区间”不是一个窗口，只能算近似
        ULONG64 i1 = 0, k1 = 0, u1 = 0, i2 = 0, k2 = 0, u2 = 0;
        GetSystemTimes((FILETIME*)&i1, (FILETIME*)&k1, (FILETIME*)&u1);
        Sleep(700);
        GetSystemTimes((FILETIME*)&i2, (FILETIME*)&k2, (FILETIME*)&u2);
        ULONG64 di = i2 - i1, dt = (k2 - k1) + (u2 - u1);
        double v = dt ? (1.0 - (double)di / (double)dt) * 100.0 : 0.0;
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        s->cpu = v; s->cpuEma = v;
    }

    MEMORYSTATUSEX ms; ZeroMemory(&ms, sizeof(ms)); ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms))
    {
        s->memTotalGB = ms.ullTotalPhys / 1073741824.0;
        s->memUsedGB  = (ms.ullTotalPhys - ms.ullAvailPhys) / 1073741824.0;
        s->availMB    = ms.ullAvailPhys / 1048576.0;
    }

    s->tempSens = nm_sens_temp(&s->sensErrCode, s->sensErrReason, sizeof(s->sensErrReason));
    s->sensValid = s->tempSens > 0.0 ? 1u : 0u;
    s->tempPkg = 0.0;
    s->ledPagesIn = -1;
    s->ledAgeMs = 0xFFFFFFFFu;      // 没对账
}

// ---------------- 进程 Top（只按工作集排，不算单进程 CPU） ----------------
// 只保留前 cap 个：边扫边插，绝不先写满再排（第一版就是写成 out[cnt++] 越界，把栈踩坏，
// 结果最大那个进程的工作集读出来是 6.6 TB —— 教训记在账本 6.9）
static int nm_top_procs(NmProc* out, int cap)
{
    if (!out || cap <= 0) return 0;
    DWORD pids[1024]; DWORD need = 0;
    if (!EnumProcesses(pids, sizeof(pids), &need)) return 0;
    int n = (int)(need / sizeof(DWORD));
    if (n > 1024) n = 1024;
    int cnt = 0;
    for (int i = 0; i < n; i++)
    {
        if (pids[i] == 0) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pids[i]);
        if (!h) continue;
        PROCESS_MEMORY_COUNTERS_EX pmc; ZeroMemory(&pmc, sizeof(pmc));
        if (GetProcessMemoryInfo(h, (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof(pmc)))
        {
            DWORD mb = (DWORD)(pmc.WorkingSetSize / 1048576);
            if (mb >= 20 && (cnt < cap || mb > out[cap - 1].wsMB))
            {
                wchar_t path[260] = L""; wchar_t nm[48] = L"";
                if (GetModuleFileNameExW(h, NULL, path, 260) > 0)
                    wcsncpy_s(nm, 48, wcsrchr(path, L'\\') ? wcsrchr(path, L'\\') + 1 : path, _TRUNCATE);
                else
                    wcscpy_s(nm, 48, L"?");
                if (nm[0])
                {
                    int pos = cnt < cap ? cnt : cap - 1;
                    if (cnt < cap) cnt++;
                    wcsncpy_s(out[pos].name, 48, nm, _TRUNCATE);
                    out[pos].wsMB = mb;
                    out[pos].pid = pids[i];
                    while (pos > 0 && out[pos].wsMB > out[pos - 1].wsMB)
                    {
                        NmProc t = out[pos]; out[pos] = out[pos - 1]; out[pos - 1] = t;
                        pos--;
                    }
                }
            }
        }
        CloseHandle(h);
    }
    return cnt;
}

// ---------------- 输出 ----------------
// 一律写 UTF-8 字节：管道/重定向必然通，真控制台先临时切成 65001 再写回原 CP。
// （第一版按 FILE_TYPE 分支用 WriteConsoleW，在“控制台存在但 stdout 被接管”的场景里整段静默丢失）
static void nm_emit(const wchar_t* s)
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!h || h == INVALID_HANDLE_VALUE) return;
    DWORD ft = GetFileType(h);
    UINT oldCp = 0;
    bool restore = false;
    if (ft == FILE_TYPE_CHAR)
    {
        oldCp = GetConsoleOutputCP();
        if (oldCp != CP_UTF8) { SetConsoleOutputCP(CP_UTF8); restore = true; }
    }
    DWORD need = WideCharToMultiByte(CP_UTF8, 0, s, -1, NULL, 0, NULL, NULL);
    if (need > 1)
    {
        char* u = (char*)HeapAlloc(GetProcessHeap(), 0, need);
        if (u)
        {
            WideCharToMultiByte(CP_UTF8, 0, s, -1, u, need, NULL, NULL);
            DWORD wrote = 0;
            WriteFile(h, u, (DWORD)(need - 1), &wrote, NULL);
            HeapFree(GetProcessHeap(), 0, u);
        }
    }
    if (restore) SetConsoleOutputCP(oldCp);
}

// 快照存在且界面在跑，就一律用快照（口径与条上一致）；只是过了 5 秒就标 snapshot_stale
static const char* nm_source_str(const NmStatus* s, int fresh)
{
    if (fresh) return "snapshot";
    return s->uiRunning ? "snapshot_stale" : "self";
}

// out 必须由调用方先置空（out[0]=0）
static void nm_format_text(const NmStatus* s, int fresh, const NmProc* procs, int np, wchar_t* out, int cap)
{
    double pct = s->memTotalGB > 0 ? (s->memUsedGB / s->memTotalGB * 100.0) : 0.0;
    double tp = s->tempPkg > 0 ? s->tempPkg : s->tempSens;
    const wchar_t* show = s->showMode == 0 ? L"刘海条" : (s->showMode == 1 ? L"任务栏" : L"不显示");
    const wchar_t* esrc = s->tempPkg > 0 ? L"HWiNFO" : (s->tempSens > 0 ? L"Sens(MSR)" : nm_sens_reason(s->sensErrCode));

    wchar_t t1[64];
    if (tp > 0) swprintf_s(t1, 64, L"%.0f℃", tp);
    else wcscpy_s(t1, 64, L"温度暂无");

    wchar_t head[256];
    if (fresh)
        swprintf_s(head, 256, L"NotchMon %ls · %ls · %ls · 运行 %lu 分 %lu 秒 · 快照 %lu 毫秒前\n",
                   NM_VER_STR, show, s->elevated ? L"提权" : L"普通权限",
                   (unsigned long)(s->upSec / 60), (unsigned long)(s->upSec % 60),
                   (unsigned long)(s->tick ? (GetTickCount() - s->tick) : 0));
    else if (s->uiRunning)
        swprintf_s(head, 256, L"NotchMon %ls · %ls · %ls · 运行 %lu 分 %lu 秒 · 快照 %lu 毫秒前（界面忙，数字是最后一次刷新）\n",
                   NM_VER_STR, show, s->elevated ? L"提权" : L"普通权限",
                   (unsigned long)(s->upSec / 60), (unsigned long)(s->upSec % 60),
                   (unsigned long)(s->tick ? (GetTickCount() - s->tick) : 0));
    else
        wcscpy_s(head, 256, L"NotchMon 未运行（下面是现采值，CPU 为 700ms 区间近似）\n");

    wchar_t line2[256];
    if (esrc[0])
        swprintf_s(line2, 256, L"CPU %.0f%%（条上均值 %.0f%%） · 内存 %.0f%%（%.1f/%.1fG） · 可用 %.0fM · %ls（%ls）\n",
                   s->cpu, s->cpuEma, pct, s->memUsedGB, s->memTotalGB,
                   s->availMB, t1, esrc);
    else
        swprintf_s(line2, 256, L"CPU %.0f%%（条上均值 %.0f%%） · 内存 %.0f%%（%.1f/%.1fG） · 可用 %.0fM · %ls\n",
                   s->cpu, s->cpuEma, pct, s->memUsedGB, s->memTotalGB,
                   s->availMB, t1);
    wcscat_s(out, cap, head);
    wcscat_s(out, cap, line2);
    wchar_t sceneLine[256];
    const wchar_t* sceneProse = nm_scene_valid(s) ? nm_scene_tag(s) : L"未判定";
    swprintf_s(sceneLine, 256, L"场景观察 %ls · 最近有效判定 %lld ms 前 · CPU 样本 %lld ms 前（其他活动不代表空闲；无收益结论）\n",
               sceneProse, nm_age(s->sceneTick), nm_age(s->cpuTick));
    wcscat_s(out, cap, sceneLine);
    wchar_t responseLine[256];
    swprintf_s(responseLine, 256, L"本程序消息响应 %lld ms · 回执 %lld ms 前 · 待回执 %lld ms · 最近 60 s 共 %lu 次/最大 %lu ms（不代表其他应用）\n",
        s->uiResponseTick ? (long long)s->uiResponseMs : -1LL, nm_age(s->uiResponseTick),
        nm_age(s->uiPendingTick), (unsigned long)s->uiResponseN, (unsigned long)s->uiResponseMax);
    wcscat_s(out, cap, responseLine);

    if (fresh || s->uiRunning)
    {
        wchar_t line3[320];
        // 账本时间戳：0xFFFFFFFF 是“还没对过账”的哨兵值，别把它当毫秒打出来
        wchar_t ledAge[40];
        if (s->ledAgeMs == 0xFFFFFFFFu) wcscpy_s(ledAge, 40, L"首拍");
        else swprintf_s(ledAge, 40, L"%lu 毫秒前", (unsigned long)s->ledAgeMs);
        if (s->ledPagesIn >= 0)
            swprintf_s(line3, 320, L"账本 可用%lluM · 待机%lluM · 空闲%lluM · 非分页%lluM · 分页池%lluM · 硬缺页%lld/s · %ls\n",
                       s->ledAvailMB, s->ledStandbyMB, s->ledFreeZeroMB, s->ledNonpagedMB, s->ledPagedMB,
                       (long long)s->ledPagesIn, ledAge);
        else
            swprintf_s(line3, 320, L"账本 可用%lluM · 待机%lluM · 空闲%lluM · 非分页%lluM · 分页池%lluM · 硬缺页 未知（首拍或采样间隔不足）/s\n",
                       s->ledAvailMB, s->ledStandbyMB, s->ledFreeZeroMB, s->ledNonpagedMB, s->ledPagedMB);
        wcscat_s(out, cap, line3);

        wchar_t line4[320];
        const wchar_t* guardText = s->guardState == 2 ? L"暂停（安全闸关闭）" :
                                   (s->guardState == 1 ? L"开" : L"关");
        swprintf_s(line4, 320, L"守护 %ls · 可用<%lluM 且 硬缺页>%lld/s 连续 3 拍 · 待机>%lluM · 冷却 %llu 秒\n",
                   guardText, s->cfgAvailMB, (long long)s->cfgPagesIn,
                   s->cfgStandbyMB, s->cfgCooldownS);
        wcscat_s(out, cap, line4);

        if (s->gdiObj || s->userObj)
        {
            wchar_t line5[96];
            swprintf_s(line5, 96, L"界面句柄 GDI %lu · USER %lu（长跑看趋势，一直涨就是漏）\n",
                       (unsigned long)s->gdiObj, (unsigned long)s->userObj);
            wcscat_s(out, cap, line5);
        }
    }

    if (np > 0)
    {
        wcscat_s(out, cap, L"占用最高：");
        for (int i = 0; i < np; i++)
        {
            wchar_t it[80];
            swprintf_s(it, 96, L"%ls%ls(%lu) %luM", i ? L" · " : L"", procs[i].name, procs[i].pid, procs[i].wsMB);
            wcscat_s(out, cap, it);
        }
        wcscat_s(out, cap, L"\n");
    }
}

static void nm_format_json(const NmStatus* s, int fresh, const NmProc* procs, int np, wchar_t* out, int cap)
{
    double pct = s->memTotalGB > 0 ? (s->memUsedGB / s->memTotalGB * 100.0) : 0.0;
    int tempOk = (s->tempPkg > 0 || s->tempSens > 0);
    double tp = s->tempPkg > 0 ? s->tempPkg : s->tempSens;
    const char* tsrc = s->tempPkg > 0 ? "hwinfo" : (s->tempSens > 0 ? "sens" : "none");
    const wchar_t* bTrue = L"true", *bFalse = L"false";
    long long age = (s->uiRunning && s->tick) ? (long long)(GetTickCount() - s->tick) : -1;

    wchar_t b[4096];
    // 发布者报告的运行状态与快照新鲜度分开：过期数据不能冒充新鲜，也不能冒充已退出。
    swprintf_s(b, 4096,
        L"{\"ok\":true,\"source\":\"%hs\",\"version\":\"%ls\","
        L"\"snapshot_age_ms\":%lld,\"ui_running\":%ls,\"snapshot_fresh\":%ls,\"show\":\"%ls\",\"elevated\":%ls,"
        L"\"cpu_pct\":%.1f,\"cpu_ema_pct\":%.1f,"
        L"\"cpu_sample_age_ms\":%lld,\"scene\":{\"tag\":\"%ls\",\"valid\":%ls,\"age_ms\":%lld,\"source\":\"heuristic_v1\"},"
        L"\"mem_total_gb\":%.2f,\"mem_used_gb\":%.2f,\"mem_pct\":%.1f,\"avail_mb\":%.0f,"
        L"\"temp_ok\":%ls,\"temp_c\":%.1f,\"temp_source\":\"%hs\",\"temp_pkg_c\":%.1f,\"temp_sens_c\":%.1f,"
        L"\"temp_err_code\":%u,\"temp_err_reason\":\"%hs\","
        L"\"cores_c\":[",
        nm_source_str(s, fresh), NM_VER_STR, age,
        s->uiRunning ? bTrue : bFalse, fresh ? bTrue : bFalse,
        s->showMode == 0 ? L"notch" : (s->showMode == 1 ? L"taskbar" : L"off"),
        s->elevated ? bTrue : bFalse,
        s->cpu, s->cpuEma,
        nm_age(s->cpuTick), nm_scene_tag(s), nm_scene_valid(s) ? bTrue : bFalse, nm_age(s->sceneTick),
        s->memTotalGB, s->memUsedGB, pct, s->availMB,
        tempOk ? bTrue : bFalse, tp, tsrc, s->tempPkg, s->tempSens,
        s->sensErrCode, s->sensErrReason);

    int nc = 0;
    for (int i = 0; i < (int)s->hwNCore && i < NM_CORES_MAX; i++)
        if (s->core[i] > 0.0)
        {
            wchar_t x[32];
            swprintf_s(x, 32, L"%ls%.1f", nc ? L"," : L"", s->core[i]);
            wcscat_s(b, 4096, x);
            nc++;
        }

    wchar_t tail[2048];
    swprintf_s(tail, 2048,
        L"],\"ledger\":{\"ok\":%ls,\"avail_mb\":%llu,\"standby_mb\":%llu,\"free_zero_mb\":%llu,"
        L"\"commit_mb\":%llu,\"commit_limit_mb\":%llu,\"nonpaged_mb\":%llu,\"paged_mb\":%llu,"
        L"\"pages_in_per_sec\":%lld,\"age_ms\":%lld},"
        L"\"guard\":{\"on\":%ls,\"state\":\"%ls\",\"avail_below_mb\":%llu,\"pages_in_above\":%lld,\"standby_above_mb\":%llu,\"cooldown_s\":%llu},"
        L"\"handles\":{\"gdi\":%lu,\"user\":%lu},"
        L"\"queue\":{\"value\":%d,\"valid\":%ls,\"age_ms\":%lld},"
        L"\"self_response\":{\"last_ms\":%lld,\"valid\":%ls,\"age_ms\":%lld,\"pending_age_ms\":%lld,\"window_ms\":60000,\"count\":%lu,\"max_ms\":%lld},"
        L"\"sampler\":{\"last_work_ms\":%lld,\"age_ms\":%lld,\"taskbar_deferred\":%u,\"budget_cut\":%u},"
        L"\"top\":[",
        fresh && nm_ledger_age(s) >= 0 && nm_ledger_age(s) < 30000 ? bTrue : bFalse,
        s->ledAvailMB, s->ledStandbyMB, s->ledFreeZeroMB,
        s->ledCommitMB, s->ledCommitLimitMB, s->ledNonpagedMB, s->ledPagedMB,
        (long long)s->ledPagesIn, nm_ledger_age(s),
        s->guardOn ? bTrue : bFalse, s->guardState == 2 ? L"paused" :
            (s->guardState == 1 ? L"on" : L"off"), s->cfgAvailMB, (long long)s->cfgPagesIn,
        s->cfgStandbyMB, s->cfgCooldownS,
        (unsigned long)s->gdiObj, (unsigned long)s->userObj,
        s->queueTick && nm_age(s->queueTick) < 30000 ? s->queue : -1,
        s->queueTick && nm_age(s->queueTick) < 30000 && s->queue >= 0 ? bTrue : bFalse, nm_age(s->queueTick),
        s->uiResponseTick ? (long long)s->uiResponseMs : -1LL,
        fresh && s->uiResponseTick && nm_age(s->uiResponseTick) < 5000 ? bTrue : bFalse,
        nm_age(s->uiResponseTick), nm_age(s->uiPendingTick),
        (unsigned long)s->uiResponseN, s->uiResponseN ? (long long)s->uiResponseMax : -1LL,
        s->samplerTick ? (long long)s->samplerWorkMs : -1LL, nm_age(s->samplerTick),
        s->tbDeferred, s->sampCut);
    wcscat_s(b, 4096, tail);

    for (int i = 0; i < np; i++)
    {
        char an[64] = "";
        WideCharToMultiByte(CP_UTF8, 0, procs[i].name, -1, an, 64, "?", NULL);
        for (char* c = an; *c; c++) if ((unsigned char)*c >= 0x80) *c = '?';   // 保持 JSON 纯 ASCII
        wchar_t x[200];
        swprintf_s(x, 200, L"%ls{\"name\":\"%hs\",\"pid\":%lu,\"ws_mb\":%lu}", i ? L"," : L"", an, procs[i].pid, procs[i].wsMB);
        wcscat_s(b, 4096, x);
    }
    swprintf_s(out, cap, L"%ls]}\n", b);
}

// ---------------- 入口：两个程序共用 ----------------
// 参数：--json（机器读）/ 默认文本。返回退出码。
static int nm_run_cli(const wchar_t* args)
{
    int json = (args && wcsstr(args, L"--json")) ? 1 : 0;

    NmStatus s;
    int have = nm_shm_read(&s);
    int live = have && s.uiRunning;
    int fresh = live && nm_fresh(&s, 5000);
    if (!live) nm_collect_self(&s);   // 只有界面真的没在跑才现采，避免同一条命令两种口径

    NmProc procs[5];
    int np = nm_top_procs(procs, 5);

    static wchar_t buf[6144];
    buf[0] = 0;
    if (json) nm_format_json(&s, fresh, procs, np, buf, 6144);
    else      nm_format_text(&s, fresh, procs, np, buf, 6144);

    nm_emit(buf);
    return 0;
}

