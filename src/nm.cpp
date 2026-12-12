// nm.exe —— NotchMon 状态取数口（控制台子系统，供人和 AI 直接调用）
// 用法：nm status [--json]
// 说明：优先读界面进程写好的快照（与条上数字完全一致）；界面没跑就现采，温度读不到写 none，不猜。
#include <windows.h>
#include "nm_status.h"

int wmain(int argc, wchar_t** argv)
{
    wchar_t args[256] = L"";
    int i0 = 1;
    if (argc > 1 && (!_wcsicmp(argv[1], L"status") || !_wcsicmp(argv[1], L"st"))) i0 = 2;
    else if (argc > 1 && argv[1][0] != L'-')
    {
        nm_emit(L"用法：nm status [--json]\n");
        return 2;
    }
    for (int i = i0; i < argc; i++)
    {
        wcscat_s(args, 256, argv[i]);
        wcscat_s(args, 256, L" ");
    }
    return nm_run_cli(args);
}
