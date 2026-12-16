// 本程序消息队列的延迟探针；不测其他应用，不产生系统优化收益结论。
#pragma once
#include <windows.h>

struct NmResponse
{
    volatile LONG done = 0, elapsed = 0; // UI 写入 elapsed 后发布 done
    DWORD pending = 0, lastAt = 0;       // 以下只有采样线程访问
    DWORD at[60] = {}, ms[60] = {};
    unsigned head = 0;
    int last = -1;
};

static inline void NmResponseAck(NmResponse& r, DWORD ticket, DWORD now)
{
    InterlockedExchange(&r.elapsed, (LONG)(now - ticket));
    InterlockedExchange(&r.done, (LONG)ticket);
}

// 已获 UI 确认但采样线程尚未取走时，不应报告界面仍在等待。
static inline DWORD NmResponsePending(NmResponse& r)
{
    return r.pending && (DWORD)InterlockedCompareExchange(&r.done, 0, 0) != r.pending ? r.pending : 0;
}

// 每个采样周期最多一个请求；界面卡住时不堆积探针，不同步等消息线程。
static inline void NmResponsePoll(NmResponse& r, HWND window, UINT message, DWORD now)
{
    if (r.pending && (DWORD)InterlockedCompareExchange(&r.done, 0, 0) == r.pending)
    {
        r.last = (int)(DWORD)InterlockedCompareExchange(&r.elapsed, 0, 0);
        r.lastAt = r.pending + (DWORD)r.last;
        if (!r.lastAt) r.lastAt = 1;
        r.at[r.head] = r.lastAt; r.ms[r.head] = (DWORD)r.last;
        r.head = (r.head + 1) % 60;
        r.pending = 0;
    }
    if (!r.pending && window)
    {
        DWORD ticket = now ? now : 1;
        InterlockedExchange(&r.done, (LONG)(ticket - 1));
        r.pending = ticket;
        if (!PostMessageW(window, message, (WPARAM)ticket, 0)) r.pending = 0;
    }
}

static inline unsigned NmResponseWindow(const NmResponse& r, DWORD now, DWORD* maximum)
{
    unsigned count = 0; *maximum = 0;
    for (unsigned i = 0; i < 60; ++i)
        if (r.at[i] && now - r.at[i] < 60000)
        {
            ++count;
            if (r.ms[i] > *maximum) *maximum = r.ms[i];
        }
    return count;
}
