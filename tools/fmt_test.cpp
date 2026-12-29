#include <windows.h>
#include <string>
#include <cstdio>

int main()
{
    std::wstring s = L"3,262";
    wchar_t b[64];
    swprintf(b, 64, L"[%s]", s.c_str());
    wchar_t c[64];
    swprintf(c, 64, L"[%ls]", s.c_str());

    HANDLE h = CreateFileW(L"D:\\mywork\\asancleanup\\tools\\fmt_test.txt", GENERIC_WRITE, 0,
                           nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    char buf[1024];
    int n = 0;
    n += sprintf(buf + n, "size %zu ", s.size());
    for (int i = 0; i < 20 && b[i]; ++i) n += sprintf(buf + n, "%d ", (int)b[i]);
    n += sprintf(buf + n, "| ");
    for (int i = 0; i < 20 && c[i]; ++i) n += sprintf(buf + n, "%d ", (int)c[i]);
    DWORD w = 0;
    WriteFile(h, buf, n, &w, nullptr);
    CloseHandle(h);
    return 0;
}