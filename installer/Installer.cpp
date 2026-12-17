// NotchMon 安装/卸载器 —— 单文件、无第三方运行时。
//
//   setup.exe                 安装到 C:\Program Files\NotchMon（弹一次 UAC）
//   setup.exe /dir=D:\Apps\NM 换目录
//   setup.exe /quiet          不确认、不弹结果框（给脚本用）
//   setup.exe /uninstall      卸载（安装目录里的 Uninstall.exe 就是它自己）
//   setup.exe /extractonly <dir>  只把内嵌的文件摊出来（跳版式/验收用，不写任务、不写注册表）
//
// 为什么自己做而不是 Inno/NSIS：本机没有 ISCC/makensis，装一个编译器要另一次 UAC；
// 内嵌的东西加起来不到 200 KB，自己写一个 30 KB 的壳最省事，也不带任何依赖。

#define UNICODE
#define _UNICODE
#define _WIN32_IE 0x0600
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <ole2.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#ifndef APPVERSION
// Release builds pass this value from NM_VER_STR in src/nm_status.h.
#define APPVERSION L"5.10.6"
#endif
#define REGKEY     L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\NotchMon"

struct Entry { int id; const wchar_t* rel; };
static Entry g_files[] = {
    { 101, L"NotchMon.exe" },
    { 102, L"NotchMonSens.exe" },
    { 103, L"Optimize.ps1" },
    { 104, L"IdleScan.ps1" },
    { 105, L"README.md" },
    { 106, L"tools\\setup-ui-task.ps1" },
    { 107, L"setup-optimize-task.ps1" },
    { 108, L"NotchMonGuard.exe" },
    { 109, L"tools\\setup-guard-task.ps1" },
    { 110, L"nm.exe" },
    { 111, L"IntelMSR.bin" },
};

static wchar_t g_dir[MAX_PATH] = { 0 };
static IProgressDialog* g_pd = NULL;
static bool  g_quiet = false;

static void Say(const wchar_t* s)
{
    if (g_pd) g_pd->SetLine(1, s, FALSE, NULL);
}


static void Dbg(const char* fmt, ...)
{
    wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
    wcscat_s(tmp, MAX_PATH, L"nm_setup.log");
    HANDLE f = CreateFileW(tmp, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    char buf[512]; va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) { DWORD w = 0; WriteFile(f, buf, (DWORD)n, &w, NULL); }
    CloseHandle(f);
}
static bool RunHidden(const wchar_t* cmd, DWORD* rc)
{
    STARTUPINFOW si; ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    wchar_t buf[1024];
    wcsncpy_s(buf, 1024, cmd, _TRUNCATE);
    if (!CreateProcessW(NULL, buf, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, g_dir[0] ? g_dir : NULL, &si, &pi))
        return false;
    WaitForSingleObject(pi.hProcess, INFINITE);
    if (rc) GetExitCodeProcess(pi.hProcess, rc);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

static bool MakeParentDir(const wchar_t* path)
{
    wchar_t tmp[MAX_PATH];
    wcsncpy_s(tmp, MAX_PATH, path, _TRUNCATE);
    wchar_t* slash = wcsrchr(tmp, L'\\');
    if (!slash) return true;
    *slash = 0;
    return CreateDirectoryW(tmp, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
}

static bool WriteRes(int id, const wchar_t* full)
{
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!r) return false;
    DWORD sz = SizeofResource(NULL, r);
    HGLOBAL g = LoadResource(NULL, r);
    if (!g) return false;
    void* p = LockResource(g);
    if (!p) return false;
    MakeParentDir(full);
    HANDLE f = CreateFileW(full, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(f, p, sz, &wrote, NULL) && wrote == sz;
    CloseHandle(f);
    return ok;
}

static bool ExtractPayload(const wchar_t* dir)
{
    for (Entry& e : g_files)
    {
        wchar_t full[MAX_PATH];
        swprintf_s(full, MAX_PATH, L"%s\\%s", dir, e.rel);
        const wchar_t* name = wcsrchr(e.rel, L'\\');
        Say(name ? name + 1 : e.rel);
        if (!WriteRes(e.id, full)) return false;
    }
    return true;
}

static bool MakeShortcut(const wchar_t* lnk, const wchar_t* target, const wchar_t* workdir, const wchar_t* desc)
{
    IShellLinkW* sl = NULL;
    HRESULT hc = CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl);
    if (FAILED(hc))
        return false;
    sl->SetPath(target);
    sl->SetWorkingDirectory(workdir);
    sl->SetDescription(desc);
    sl->SetIconLocation(target, 0);
    IPersistFile* pf = NULL;
    bool ok = false;
    if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) {
        MakeParentDir(lnk);
        ok = SUCCEEDED(pf->Save(lnk, TRUE));
        pf->Release();
    }
    sl->Release();
    return ok;
}

static bool AddUninstallKey(void)
{
    HKEY k = NULL;
    LONG rr = RegCreateKeyExW(HKEY_LOCAL_MACHINE, REGKEY, 0, NULL, 0, KEY_WRITE, NULL, &k, NULL);
    if (rr != ERROR_SUCCESS)
        return false;
    wchar_t exe[MAX_PATH], uninst[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    swprintf_s(uninst, MAX_PATH, L"\"%s\\Uninstall.exe\" /uninstall", g_dir);
    auto set_sz = [&](const wchar_t* name, const wchar_t* val) {
        RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)val, (DWORD)((wcslen(val) + 1) * sizeof(wchar_t)));
    };
    (void)exe;
    set_sz(L"DisplayName", L"NotchMon");
    set_sz(L"DisplayVersion", APPVERSION);
    set_sz(L"Publisher", L"HolyMelody");
    set_sz(L"InstallLocation", g_dir);
    set_sz(L"DisplayIcon", L"C:\\Windows\\System32\\shell32.dll,13");
    set_sz(L"UninstallString", uninst);
    DWORD one = 1;
    RegSetValueExW(k, L"NoModify", 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
    RegSetValueExW(k, L"NoRepair", 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
    RegCloseKey(k);
    return true;
}

static void RemoveShortcuts(void)
{
    wchar_t desk[MAX_PATH], start[MAX_PATH];
    if (SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, desk) == S_OK) {
        wchar_t p[MAX_PATH]; swprintf_s(p, MAX_PATH, L"%s\\NotchMon.lnk", desk); DeleteFileW(p);
    }
    if (SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, 0, start) == S_OK) {
        wchar_t p[MAX_PATH]; swprintf_s(p, MAX_PATH, L"%s\\NotchMon.lnk", start); DeleteFileW(p);
        wchar_t d[MAX_PATH]; swprintf_s(d, MAX_PATH, L"%s\\NotchMon", start); RemoveDirectoryW(d);
    }
}

static void CreateShortcuts(void)
{
    wchar_t exe[MAX_PATH], desk[MAX_PATH], start[MAX_PATH];
    swprintf_s(exe, MAX_PATH, L"%s\\NotchMon.exe", g_dir);
    if (SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, desk) == S_OK) {
        wchar_t p[MAX_PATH]; swprintf_s(p, MAX_PATH, L"%s\\NotchMon.lnk", desk);
        MakeShortcut(p, exe, g_dir, L"刘海条监控 + 一键内存优化");
    }
    if (SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, 0, start) == S_OK) {
        wchar_t p[MAX_PATH]; swprintf_s(p, MAX_PATH, L"%s\\NotchMon.lnk", start);
        MakeShortcut(p, exe, g_dir, L"刘海条监控 + 一键内存优化");
    }
}

static void StopRunning(void)
{
    Say(L"关闭正在运行的 NotchMon…");
    RunHidden(L"taskkill.exe /f /im NotchMon.exe", NULL);
    RunHidden(L"taskkill.exe /f /im NotchMonSens.exe", NULL);
    Sleep(800);
}

static bool InstallTasks(void)
{
    Say(L"注册登录自启与优化任务…");
    wchar_t cmd[1024];
    swprintf_s(cmd, 1024, L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"%s\\tools\\setup-ui-task.ps1\"", g_dir);
    RunHidden(cmd, NULL);
    swprintf_s(cmd, 1024, L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"%s\\setup-optimize-task.ps1\"", g_dir);
    DWORD rc = 1;
    RunHidden(cmd, &rc);
    // 守护清理任务：安装器本身就是提权的，顺手把 NotchMonPurge 建出来（不需要用户再点 UAC）
    swprintf_s(cmd, 1024, L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"%s\\tools\\setup-guard-task.ps1\"", g_dir);
    RunHidden(cmd, NULL);
    return true;   // 任务装不上也不该把整台机的安装判失败：界面会退回 -NoElevate
}

static int DoInstall(void)
{
    Say(L"准备目录…");
    CreateDirectoryW(g_dir, NULL);
    wchar_t diag[MAX_PATH]; swprintf_s(diag, MAX_PATH, L"%s\\diag", g_dir);
    CreateDirectoryW(diag, NULL);

    Say(L"展开文件…");
    if (!ExtractPayload(g_dir)) {
        MessageBoxW(NULL, L"展开文件失败，安装中止。\n可能是磁盘满或没有写权限。", L"NotchMon", MB_OK | MB_ICONERROR);
        return 2;
    }

    // 卸载器就是自己：复制一份到安装目录
    wchar_t self[MAX_PATH], un[MAX_PATH];
    GetModuleFileNameW(NULL, self, MAX_PATH);
    swprintf_s(un, MAX_PATH, L"%s\\Uninstall.exe", g_dir);
    CopyFileW(self, un, FALSE);

    InstallTasks();
    Say(L"建快捷方式…");
    CreateShortcuts();
    Say(L"写卸载信息…");
    AddUninstallKey();
    return 0;
}

static DWORD g_t0 = GetTickCount();
static int DoUninstall(void)
{
    Say(L"删除计划任务…");
    RunHidden(L"schtasks.exe /delete /tn NotchMonUI /f", NULL);
    RunHidden(L"schtasks.exe /delete /tn NotchMonSens /f", NULL);
    RunHidden(L"schtasks.exe /delete /tn NotchMonOptimize /f", NULL);
    RunHidden(L"schtasks.exe /delete /tn NotchMonPurge /f", NULL);   // 守护任务：早先漏删，装完残留
    StopRunning();
    Say(L"删除快捷方式与注册表…");
    RemoveShortcuts();
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, REGKEY);

    Say(L"删除文件…");
    // 自己删自己做不到：复制一份到 %TEMP%，由它等本进程退出后清目录，再连自己一起删掉
    wchar_t tmpDir[MAX_PATH]; GetTempPathW(MAX_PATH, tmpDir);
    wchar_t helper[MAX_PATH];
    swprintf_s(helper, MAX_PATH, L"%snm_uninst_%lu.exe", tmpDir, (unsigned long)GetCurrentProcessId());
    wchar_t self[MAX_PATH]; GetModuleFileNameW(NULL, self, MAX_PATH);
    BOOL copied = CopyFileW(self, helper, FALSE);
    wchar_t cmd[900];
    if (copied)
        swprintf_s(cmd, 900, L"\"%s\" /cleanup \"%s\" %lu", helper, g_dir, (unsigned long)GetCurrentProcessId());
    else
        swprintf_s(cmd, 900, L"\"%s\" /cleanup \"%s\" 0", self, g_dir);
    STARTUPINFOW si; ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    BOOL cr = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    if (cr) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    return 0;
}

static bool DeleteTree(const wchar_t* dir)
{
    WIN32_FIND_DATAW fd;
    wchar_t pat[MAX_PATH];
    swprintf_s(pat, MAX_PATH, L"%s\\*", dir);
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return RemoveDirectoryW(dir) != FALSE;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        wchar_t full[MAX_PATH];
        swprintf_s(full, MAX_PATH, L"%s\\%s", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            DeleteTree(full);
        } else {
            SetFileAttributesW(full, FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(full);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return RemoveDirectoryW(dir) != FALSE;
}

// 等卸载主进程退出后清目录，最后把自己删掉
static int DoCleanup(const wchar_t* dir, DWORD pid)
{
    if (pid) {
        HANDLE hp = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (hp) { WaitForSingleObject(hp, 60000); CloseHandle(hp); }
    }
    DeleteTree(dir);
    for (int i = 0; i < 30; i++) {
        if (GetFileAttributesW(dir) == INVALID_FILE_ATTRIBUTES) break;
        Sleep(200);
        DeleteTree(dir);
    }
    wchar_t self[MAX_PATH]; GetModuleFileNameW(NULL, self, MAX_PATH);
    wchar_t cmd[900];
    swprintf_s(cmd, 900, L"cmd.exe /c ping -n 4 127.0.0.1 >nul & del /f /q \"%s\"", self);
    STARTUPINFOW si; ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
    return 0;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    LPWSTR cl = GetCommandLineW();

    // /cleanup "<目录>" <pid>：卸载尾巴，等主进程退出后删目录与自身
    if (cl && wcsstr(cl, L"/cleanup")) {
        const wchar_t* p = wcsstr(cl, L"/cleanup") + 8;
        while (*p == L' ') p++;
        wchar_t dir[MAX_PATH] = { 0 }; int n = 0;
        if (*p == L'"') { p++; while (*p && *p != L'"' && n < MAX_PATH - 1) dir[n++] = *p++; p++; }
        else { while (*p && *p != L' ' && n < MAX_PATH - 1) dir[n++] = *p++; }
        while (*p == L' ') p++;
        DWORD pid = 0;
        while (*p >= L'0' && *p <= L'9') { pid = pid * 10 + (*p - L'0'); p++; }
        if (dir[0]) return DoCleanup(dir, pid);
        return 0;
    }

    bool uninstall = cl && wcsstr(cl, L"/uninstall");
    if (cl && wcsstr(cl, L"/quiet")) g_quiet = true;

    // 目录：/dir=XXX，默认 Program Files\NotchMon
    if (cl) {
        const wchar_t* d = wcsstr(cl, L"/dir=");
        if (d) {
            d += 5;
            int n = 0;
            if (*d == L'"') {
                d++;
                while (*d && *d != L'"' && n < MAX_PATH - 1) g_dir[n++] = *d++;
            } else {
                while (*d && *d != L' ' && n < MAX_PATH - 1) g_dir[n++] = *d++;
            }
            g_dir[n] = 0;
        }
    }
    if (!g_dir[0]) {
        if (uninstall) {
            // 卸载：目录就是自己所在的那一层，不再依赖 /dir
            wchar_t self[MAX_PATH]; GetModuleFileNameW(NULL, self, MAX_PATH);
            wchar_t* p = wcsrchr(self, L'\\');
            if (p) *p = 0;
            wcscpy_s(g_dir, MAX_PATH, self);
        } else {
            wchar_t pf[MAX_PATH] = L"C:\\Program Files";
            SHGetFolderPathW(NULL, CSIDL_PROGRAM_FILES, NULL, 0, pf);
            swprintf_s(g_dir, MAX_PATH, L"%s\\NotchMon", pf);
        }
    }

    // 只摊文件（验收用，不需要管理员）
    if (cl) {
        const wchar_t* e = wcsstr(cl, L"/extractonly");
        if (e) {
            const wchar_t* p = e + 12;
            while (*p == L' ') p++;
            wchar_t dir[MAX_PATH] = { 0 }; int n = 0;
            if (*p == L'"') { p++; while (*p && *p != L'"' && n < MAX_PATH - 1) dir[n++] = *p++; }
            else { while (*p && *p != L' ' && n < MAX_PATH - 1) dir[n++] = *p++; }
            dir[n] = 0;
            CreateDirectoryW(dir, NULL);
            wchar_t diag[MAX_PATH]; swprintf_s(diag, MAX_PATH, L"%s\\diag", dir);
            CreateDirectoryW(diag, NULL);
            return ExtractPayload(dir) ? 0 : 2;
        }
    }

    if (!g_quiet) {
        wchar_t msg[700];
        if (uninstall)
            swprintf_s(msg, 700, L"要从 %s 卸载 NotchMon 吗？\n\n会一并删除两个计划任务和快捷方式。", g_dir);
        else
            swprintf_s(msg, 700, L"把 NotchMon %s 装到\n%s 吗？\n\n会注册两个计划任务（登录自启 + 一键优化），装完立刻可用。", APPVERSION, g_dir);
        if (MessageBoxW(NULL, msg, L"NotchMon 安装", MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
            return 1;
    }

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (!g_quiet)
        CoCreateInstance(CLSID_ProgressDialog, NULL, CLSCTX_INPROC_SERVER, IID_IProgressDialog, (void**)&g_pd);
    if (g_pd) {
        g_pd->SetTitle(uninstall ? L"卸载 NotchMon" : L"安装 NotchMon");
        g_pd->StartProgressDialog(NULL, NULL, PROGDLG_NORMAL, NULL);
    }

    int rc = uninstall ? DoUninstall() : DoInstall();

    if (!uninstall && rc == 0) {
        wchar_t exe[MAX_PATH];
        swprintf_s(exe, MAX_PATH, L"%s\\NotchMon.exe", g_dir);
        STARTUPINFOW si; ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
        PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
        CreateProcessW(exe, NULL, NULL, NULL, FALSE, 0, NULL, g_dir, &si, &pi);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }

    if (g_pd) {
        g_pd->SetLine(1, uninstall ? L"已卸载" : L"装好了", FALSE, NULL);
        Sleep(400);
        g_pd->StopProgressDialog();
        g_pd->Release();
    }
    CoUninitialize();

    if (!g_quiet) {
        MessageBoxW(NULL, uninstall ? L"NotchMon 已卸载。\n剩下的空目录会在几秒后自己删掉。" :
                                      L"NotchMon 已装好。\n右下角托盘能看到它，顶部会有那条 700×48 的条子。",
                    L"NotchMon", MB_OK | MB_ICONINFORMATION);
    }
    return rc;
}


