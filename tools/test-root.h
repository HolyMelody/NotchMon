#pragma once
#include <windows.h>
#include <stdio.h>

// Fail closed: a test never adopts cwd or an existing directory as its data root.
static bool NmTestRoot(const wchar_t* label, wchar_t* root, size_t cap)
{
    wchar_t temp[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, temp);
    if (!n || n >= MAX_PATH || !label || !root || cap < 2) return false;
    if (!((n > 2 && temp[1] == L':') || (temp[0] == L'\\' && temp[1] == L'\\'))) return false;
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        if (_snwprintf_s(root, cap, _TRUNCATE, L"%sNotchMon_%s_%lu_%lu_%u",
                         temp, label, (unsigned long)GetCurrentProcessId(),
                         (unsigned long)GetTickCount(), attempt) <= 0) return false;
        // Leave enough space for ExpInit's fixed-size internal path buffers.
        if (wcslen(root) > 180) return false;
        if (CreateDirectoryW(root, NULL)) {
            DWORD attrs = GetFileAttributesW(root);
            return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) &&
                   !(attrs & FILE_ATTRIBUTE_REPARSE_POINT);
        }
        if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
    }
    return false;
}
