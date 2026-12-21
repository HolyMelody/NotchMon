// nm.exe —— NotchMon 状态取数口（控制台子系统，供人和 AI 直接调用）
// 用法：
//   nm status [--json]
//   nm optimize [--wait [秒]] [--open-panel] [--root 目录]
// 说明：status 优先读界面进程写好的快照（与条上数字完全一致）；界面没跑就现采，温度读不到写 none，不猜。
//       optimize 是脚本入口（G3）：往 <root>\diag\opt_request.flag 写一份文件请求，界面落盘线程约 1 秒内
//       消费，界面线程走与点「优化」同一条 DoOptimize()。--wait 等 diag\ui.log 出现本轮新的
//       "resp-wire: D3 t_done=" 行并回显 actions.csv / resp_pairs.csv 末行（需界面排队落盘）。
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nm_status.h"

static void LineText(const char* base, const char* hit, wchar_t* out, int cap)
{
    const char* ls = hit;
    while (ls > base && ls[-1] != '\n' && ls[-1] != '\r') ls--;
    const char* le = hit;
    while (*le && *le != '\n' && *le != '\r') le++;
    int n = (int)(le - ls);
    if (n > cap - 1) n = cap - 1;
    int w = MultiByteToWideChar(CP_UTF8, 0, ls, n, out, cap - 1);
    out[w > 0 ? w : 0] = 0;
}

static void LastFileLine(const wchar_t* path, wchar_t* out, int cap)
{
    out[0] = 0;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz; sz.QuadPart = 0;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0) { CloseHandle(h); return; }
    long long take = sz.QuadPart > 8192 ? 8192 : sz.QuadPart;
    LARGE_INTEGER pos; pos.QuadPart = sz.QuadPart - take;
    char* buf = (char*)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)take + 1);
    if (buf)
    {
        DWORD got = 0;
        if (SetFilePointerEx(h, pos, NULL, FILE_BEGIN) && ReadFile(h, buf, (DWORD)take, &got, NULL) && got > 0)
        {
            buf[got] = 0;
            char* le = buf + got;
            while (le > buf && (le[-1] == '\n' || le[-1] == '\r' || le[-1] == ' ')) le--;
            *le = 0;
            char* ls = le;
            while (ls > buf && ls[-1] != '\n' && ls[-1] != '\r') ls--;
            MultiByteToWideChar(CP_UTF8, 0, ls, -1, out, cap - 1);
            out[cap - 1] = 0;
        }
        HeapFree(GetProcessHeap(), 0, buf);
    }
    CloseHandle(h);
}

static int nm_request_optimize(int argc, wchar_t** argv)
{
    wchar_t root[260] = L"";
    int waitSec = 0, openPanel = 0;
    for (int i = 0; i < argc; i++)
    {
        if (!_wcsicmp(argv[i], L"--wait"))
        {
            waitSec = 15;
            if (i + 1 < argc && argv[i + 1][0] != L'-') waitSec = _wtoi(argv[++i]);
            if (waitSec < 1) waitSec = 15;
        }
        else if (!_wcsicmp(argv[i], L"--open-panel")) openPanel = 1;
        else if (!_wcsicmp(argv[i], L"--root") && i + 1 < argc) wcsncpy_s(root, 260, argv[++i], _TRUNCATE);
        else
        {
            nm_emit(L"用法：nm optimize [--wait [秒]] [--open-panel] [--root 目录]\n");
            return 2;
        }
    }
    if (!root[0])
    {
        GetModuleFileNameW(NULL, root, 260);
        wchar_t* s = wcsrchr(root, L'\\');
        if (s) *s = 0;
    }
    wchar_t exe[520], flag[520], tmp[520], diag[520], logPath[520];
    swprintf_s(exe, 520, L"%s\\NotchMon.exe", root);
    swprintf_s(diag, 520, L"%s\\diag", root);
    swprintf_s(flag, 520, L"%s\\opt_request.flag", diag);
    swprintf_s(tmp, 520, L"%s\\opt_request.tmp", diag);
    swprintf_s(logPath, 520, L"%s\\ui.log", diag);
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW(diag) == INVALID_FILE_ATTRIBUTES)
    {
        wchar_t m[700];
        swprintf_s(m, 700, L"error: 不是 NotchMon 目录（缺 NotchMon.exe 或 diag\\）：%s\n", root);
        nm_emit(m);
        return 2;
    }
    NmStatus st;
    int have = nm_shm_read(&st);
    if (!have || !st.uiRunning || !nm_fresh(&st, 5000))
    {
        nm_emit(L"error: NotchMon 界面没在运行（状态快照不可读或已过期），请求未写\n");
        return 3;
    }

    // 先记 ui.log 当前长度：--wait 只认这份偏移之后追加的行
    unsigned long long logBefore = 0;
    {
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (GetFileAttributesExW(logPath, GetFileExInfoStandard, &a))
            logBefore = ((unsigned long long)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    }

    char body[64];
    int bl = snprintf(body, sizeof(body), "opt=1\npanel=%d\n", openPanel ? 1 : 0);
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
    {
        wchar_t m[700];
        swprintf_s(m, 700, L"error: 写不了请求文件 err=%lu：%s\n", GetLastError(), tmp);
        nm_emit(m);
        return 5;
    }
    DWORD wr = 0;
    WriteFile(f, body, (DWORD)bl, &wr, NULL);
    CloseHandle(f);
    if (!MoveFileExW(tmp, flag, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        wchar_t m[700];
        swprintf_s(m, 700, L"error: 落请求文件失败 err=%lu：%s\n", GetLastError(), flag);
        nm_emit(m);
        return 5;
    }
    {
        wchar_t m[700];
        swprintf_s(m, 700, L"request: diag\\opt_request.flag written (panel=%d, root=%s)\n", openPanel ? 1 : 0, root);
        nm_emit(m);
    }
    if (waitSec <= 0) return 0;

    // --wait：等 ui.log 追加出本次请求的消费行与新的 D3 行
    DWORD t0 = GetTickCount();
    wchar_t consumed[512] = L"", fastline[512] = L"", d3line[512] = L"";
    int gotConsumed = 0, gotD3 = 0;
    while (GetTickCount() - t0 < (DWORD)waitSec * 1000u)
    {
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (GetFileAttributesExW(logPath, GetFileExInfoStandard, &a))
        {
            unsigned long long nowSz = ((unsigned long long)a.nFileSizeHigh << 32) | a.nFileSizeLow;
            if (nowSz > logBefore)
            {
                unsigned long long from = logBefore;
                if (nowSz - from > (1u << 20)) from = nowSz - (1u << 20);
                SIZE_T len = (SIZE_T)(nowSz - from);
                char* buf = (char*)HeapAlloc(GetProcessHeap(), 0, len + 1);
                if (buf)
                {
                    HANDLE h = CreateFileW(logPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
                    DWORD got = 0;
                    if (h != INVALID_HANDLE_VALUE)
                    {
                        LARGE_INTEGER pos; pos.QuadPart = (LONGLONG)from;
                        if (SetFilePointerEx(h, pos, NULL, FILE_BEGIN) && ReadFile(h, buf, (DWORD)len, &got, NULL) && got > 0)
                        {
                            buf[got] = 0;
                            const char* c = strstr(buf, "opt request: consumed");
                            if (c) { gotConsumed = 1; LineText(buf, c, consumed, 512); }
                            const char* d = NULL, *p = buf;
                            while ((p = strstr(p, "resp-wire: D3 t_done=")) != NULL) { d = p; p++; }
                            if (d && gotConsumed) { gotD3 = 1; LineText(buf, d, d3line, 512); }
                            const char* fl = NULL; p = buf;
                            while ((p = strstr(p, "fast lane:")) != NULL) { fl = p; p++; }
                            if (fl && gotConsumed) LineText(buf, fl, fastline, 512);
                        }
                        CloseHandle(h);
                    }
                    HeapFree(GetProcessHeap(), 0, buf);
                }
            }
        }
        if (gotD3) break;
        Sleep(100);
    }
    wchar_t out[4096] = L"";
    if (gotD3)
    {
        wchar_t a[1024] = L"", b[1024] = L"";
        wchar_t actPath[520], pairPath[520];
        swprintf_s(actPath, 520, L"%s\\data\\actions.csv", root);
        swprintf_s(pairPath, 520, L"%s\\data\\resp_pairs.csv", root);
        LastFileLine(actPath, a, 1024);
        LastFileLine(pairPath, b, 1024);
        swprintf_s(out, 4096, L"ui.log: %s\nui.log: %s\nui.log: %s\nactions.csv last: %s\nresp_pairs.csv last: %s\n",
                   consumed, fastline[0] ? fastline : L"(no fast lane line)", d3line, a, b);
        nm_emit(out);
        return 0;
    }
    swprintf_s(out, 4096, L"timeout: %ds 内没有看到本次请求的 resp-wire D3 行（consumed=%d，fast=%d）\n",
               waitSec, gotConsumed, fastline[0] ? 1 : 0);
    nm_emit(out);
    if (gotConsumed && fastline[0])
    {
        nm_emit(L"hint: 快车道跑了但 D3 要面板自绘 ack（10 秒窗口）；面板没亮时加 --open-panel\n");
    }
    return 4;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc > 1 && (!_wcsicmp(argv[1], L"optimize") || !_wcsicmp(argv[1], L"opt")))
        return nm_request_optimize(argc - 2, argv + 2);
    wchar_t args[256] = L"";
    int i0 = 1;
    if (argc > 1 && (!_wcsicmp(argv[1], L"status") || !_wcsicmp(argv[1], L"st"))) i0 = 2;
    else if (argc > 1 && argv[1][0] != L'-')
    {
        nm_emit(L"用法：nm status [--json] | nm optimize [--wait [秒]] [--open-panel] [--root 目录]\n");
        return 2;
    }
    for (int i = i0; i < argc; i++)
    {
        wcscat_s(args, 256, argv[i]);
        wcscat_s(args, 256, L" ");
    }
    return nm_run_cli(args);
}