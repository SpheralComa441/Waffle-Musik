/* Stands in for AppleMusic.exe and msedge.exe: appends its command line to C:\mock\launches.txt.
   As AppleMusic.exe it then shows a window until it is closed (or for 30 s), like the real app. */
#include <windows.h>
#include <stdio.h>

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmdline, int show) {
    WCHAR self[MAX_PATH];
    FILE *f = _wfopen(L"C:\\mock\\launches.txt", L"a");
    MSG m;
    (void)prev; (void)cmdline; (void)show;
    if (f) { fwprintf(f, L"%ls\n", GetCommandLineW()); fclose(f); }
    GetModuleFileNameW(NULL, self, MAX_PATH);
    if (!wcsstr(self, L"AppleMusic.exe")) return 0;
    CreateWindowW(L"STATIC", L"Apple Music", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 300, 200, NULL, NULL, inst, NULL);
    SetTimer(NULL, 0, 30000, NULL);
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (m.message == WM_TIMER && !m.hwnd) break;
        DispatchMessageW(&m);
        if (!FindWindowW(L"STATIC", L"Apple Music")) break;
    }
    f = _wfopen(L"C:\\mock\\launches.txt", L"a");
    if (f) { fwprintf(f, L"closed\n"); fclose(f); }
    return 0;
}
