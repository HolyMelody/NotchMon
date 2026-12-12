// hwsm-selftest：造一份假的 HWiNFO 共享内存，用来验证 NotchMon 的解析器。
// 只创建 Local\HWiNFO_SENS_SM2（不需要管理员），跑完自己写回 -1 并退出，界面会自动断开。
// 用法：hwsm-selftest.exe [保持秒数，默认 90]
#include <windows.h>
#include <stdio.h>
#include <string.h>

static BYTE* g_base = NULL;
static void Put(DWORD off, const void* p, size_t n) { memcpy(g_base + off, p, n); }
static void PutU32(DWORD off, DWORD v) { Put(off, &v, 4); }
static void PutStr(DWORD off, const char* s, size_t cap) { size_t n = strlen(s); if (n >= cap) n = cap - 1; memcpy(g_base + off, s, n); }

// 传感器/读数记录的布局按 NotchMon 侧读法：id@0，名字/标签@8，单位@136，末 32 字节是 Value/Min/Max/Avg
static const DWORD OFF_S = 64, SZ_S = 256, NS = 2;
static const DWORD OFF_R = 64 + 256 * 2;   // 576
static const DWORD SZ_R = 384, NR = 8;

static void Sensor(DWORD i, DWORD id, const char* name)
{
    DWORD b = OFF_S + i * SZ_S;
    PutU32(b, id);
    PutStr(b + 8, name, 120);
}

static void Reading(DWORD i, DWORD id, const char* label, const char* unit, double v)
{
    DWORD b = OFF_R + i * SZ_R;
    PutU32(b, id);
    PutStr(b + 8, label, 120);
    PutStr(b + 136, unit, 32);
    DWORD vo = b + SZ_R - 32;
    double meta[4] = { v, v, v, v };
    Put(vo, meta, sizeof(meta));
}

int wmain(int argc, wchar_t** argv)
{
    int hold = (argc > 1) ? _wtoi(argv[1]) : 90;
    if (hold < 5) hold = 5;

    DWORD total = OFF_R + SZ_R * NR + 64;
    HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, total, L"Local\\HWiNFO_SENS_SM2");
    if (!h) { wprintf(L"CreateFileMapping 失败 %lu\n", GetLastError()); return 1; }
    g_base = (BYTE*)MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!g_base) { wprintf(L"MapViewOfFile 失败 %lu\n", GetLastError()); CloseHandle(h); return 1; }
    memset(g_base, 0, total);

    PutU32(0, 0x53695748u);          // "HWiS"
    PutU32(24, OFF_S); PutU32(28, SZ_S); PutU32(32, NS);
    PutU32(36, OFF_R); PutU32(40, SZ_R); PutU32(44, NR);

    Sensor(0, 0x1000, "CPU [#0]: Intel Core i5-11300H");
    Sensor(1, 0x2000, "GPU [#0]: Intel Iris Xe");

    Reading(0, 0x1000, "CPU Package", "\xB0" "C", 45.5);
    Reading(1, 0x1000, "CPU Total",   "\xB0" "C", 46.0);   // 用来验优先级：不能被当成封装
    Reading(2, 0x1000, "Core 0",      "\xB0" "C", 44.0);
    Reading(3, 0x1000, "Core 1",      "\xB0" "C", 45.0);
    Reading(4, 0x1000, "Core 2",      "\xB0" "C", 46.0);
    Reading(5, 0x1000, "Core 3",      "\xB0" "C", 47.0);
    Reading(6, 0x1000, "Core Clock",  "MHz",      3100.0); // 单位不是 C，应被跳过
    Reading(7, 0x2000, "GPU Temperature", "\xB0" "C", 62.0); // 别的传感器，应被跳过

    wprintf(L"假表已就位：Local\\HWiNFO_SENS_SM2  %lu 字节，保持 %d 秒\n", total, hold);
    Sleep((DWORD)hold * 1000);

    // 收尾：写坏值，让界面下一拍主动断开，别留一个死映射
    double bad[4] = { -1.0, -1.0, -1.0, -1.0 };
    Put(OFF_R + SZ_R - 32, bad, sizeof(bad));
    UnmapViewOfFile(g_base);
    CloseHandle(h);
    wprintf(L"已退出并清掉假表\n");
    return 0;
}
