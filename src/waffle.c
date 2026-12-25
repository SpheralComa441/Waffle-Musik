/*
 * Waffle-Musik - Apple Music launcher for Windows (G-Sync / VRR flicker workaround)
 *
 * Sibling of Cloudy (https://github.com/SpheralComa441/Cloudy). Cloudy starts Claude Desktop
 * with Chromium switches; Apple Music for Windows is a WinUI app and has no such switches, so
 * Waffle-Musik works one level below. Two modes:
 *
 *   driver (default)  In the NVIDIA driver profile of Apple Music, and only there, force
 *                     G-SYNC off, then start the normal app. The setting is saved in the
 *                     driver: administrator rights are needed once, not at every launch.
 *   web               Open music.apple.com in its own Edge/Chrome window started with
 *                     --disable-gpu-compositing, the same switch Cloudy uses.
 *
 * The mode comes from --mode=<driver|web>, or from "mode=" in Waffle-Musik.ini next to the exe.
 * No background process: once Apple Music has been started, Waffle-Musik exits.
 */

#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <stdarg.h>
#include <stdio.h>
#include <wchar.h>
#include "nvdrs.h"

#define APP_NAME       L"Waffle-Musik"
#define CONFIG_NAME    L"Waffle-Musik.ini"
#define PROFILE_NAME   L"Waffle-Musik (Apple Music)"
#define BACKUP_KEY     L"SOFTWARE\\Waffle-Musik\\Backup"

#define AM_EXE         L"AppleMusic.exe"
#define AM_NAME        L"AppleInc.AppleMusicWin"
#define AM_PUBLISHER   L"nzyj5cx40ttqa"
#define AM_FAMILY      AM_NAME L"_" AM_PUBLISHER
#define AM_LAUNCH_URI  L"shell:AppsFolder\\" AM_FAMILY L"!App"
#define PACKAGES_KEY   L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\" \
                       L"CurrentVersion\\AppModel\\Repository\\Packages"

#define WEB_URL        L"https://music.apple.com/"
#define WEB_FLAG       L"--disable-gpu-compositing"

#define CLOSE_TIMEOUT_MS 8000

enum { MODE_DRIVER = 1, MODE_WEB = 2 };

/* What the elevated copy of ourselves was doing when it failed (reported in its exit code) */
enum { STEP_NONE, STEP_INIT, STEP_PROFILE, STEP_APP, STEP_SETTING, STEP_SAVE, STEP_VERIFY, STEP_BACKUP };

static int g_quiet;                     /* --quiet: messages on stdout instead of dialogs */

/* ------------------------------------------------------------------------- */
/* Messages                                                                  */
/* ------------------------------------------------------------------------- */

static void append(WCHAR *dst, size_t cap, const WCHAR *fmt, ...) {
    size_t len = wcslen(dst);
    va_list ap;
    if (len + 1 >= cap) return;
    va_start(ap, fmt);
    if (_vsnwprintf(dst + len, cap - len - 1, fmt, ap) < 0) dst[cap - 1] = 0;
    dst[cap - 1] = 0;
    va_end(ap);
}

static int say(UINT flags, const WCHAR *text) {
    static char utf8[16384];
    DWORD done;
    int n;
    if (!g_quiet) return MessageBoxW(NULL, text, APP_NAME, flags | MB_SETFOREGROUND);
    n = WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof(utf8) - 2, NULL, NULL);
    if (n > 0) {
        utf8[n - 1] = '\n';
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), utf8, (DWORD)n, &done, NULL);
    }
    return (flags & MB_YESNO) ? IDYES : IDOK;
}

/* ------------------------------------------------------------------------- */
/* Apple Music: installed package, running process, launch                   */
/* ------------------------------------------------------------------------- */

typedef struct {
    int found;
    WCHAR version[64];
    WCHAR exe[MAX_PATH * 2];
} AppleMusic;

static AppleMusic g_am;

/* AppleInc.AppleMusicWin_<version>_<arch>__nzyj5cx40ttqa, main package only */
static int parse_package(const WCHAR *full, unsigned ver[4]) {
    size_t n = wcslen(AM_NAME), len = wcslen(full), p = wcslen(AM_PUBLISHER);
    if (len < n + p + 2 || _wcsnicmp(full, AM_NAME L"_", n + 1) != 0) return 0;
    if (_wcsicmp(full + len - p, AM_PUBLISHER) != 0 || full[len - p - 1] != L'_') return 0;
    if (wcsstr(full, L"_neutral_")) return 0;   /* bundle / resource packages have no exe */
    return swscanf(full + n + 1, L"%u.%u.%u.%u", &ver[0], &ver[1], &ver[2], &ver[3]) == 4;
}

/* WindowsApps cannot be listed without elevation, the per-user package registry can */
static void find_apple_music(void) {
    unsigned best[4] = {0}, ver[4];
    WCHAR name[512], root[MAX_PATH * 2 - 32];
    HKEY packages;
    DWORD i;

    if (RegOpenKeyExW(HKEY_CURRENT_USER, PACKAGES_KEY, 0, KEY_READ, &packages) != ERROR_SUCCESS) return;
    for (i = 0;; i++) {
        DWORD n = ARRAYSIZE(name), size = sizeof(root), k;
        LONG r = RegEnumKeyExW(packages, i, name, &n, NULL, NULL, NULL, NULL);
        if (r == ERROR_MORE_DATA) continue;
        if (r != ERROR_SUCCESS) break;
        if (!parse_package(name, ver)) continue;
        if (RegGetValueW(packages, name, L"PackageRootFolder", RRF_RT_REG_SZ, NULL, root, &size) != ERROR_SUCCESS) continue;
        for (k = 0; k < 3 && ver[k] == best[k]; k++) {}
        if (g_am.found && ver[k] <= best[k]) continue;
        memcpy(best, ver, sizeof(best));
        g_am.found = 1;
        g_am.version[0] = g_am.exe[0] = 0;
        append(g_am.version, ARRAYSIZE(g_am.version), L"%u.%u.%u.%u", ver[0], ver[1], ver[2], ver[3]);
        append(g_am.exe, ARRAYSIZE(g_am.exe), L"%ls\\" AM_EXE, root);
    }
    RegCloseKey(packages);
}

/* PID of the running app in this session, 0 if it is not running */
static DWORD running_pid(void) {
    PROCESSENTRY32W pe = { .dwSize = sizeof(pe) };
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    DWORD pid = 0, mine = 0, other;
    if (snap == INVALID_HANDLE_VALUE) return 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &mine);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, AM_EXE) == 0 &&
                ProcessIdToSessionId(pe.th32ProcessID, &other) && other == mine) {
                pid = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

static BOOL CALLBACK close_window(HWND w, LPARAM pid) {
    DWORD owner = 0;
    GetWindowThreadProcessId(w, &owner);
    if (owner == (DWORD)pid && IsWindowVisible(w)) PostMessageW(w, WM_CLOSE, 0, 0);
    return TRUE;
}

/* Ask nicely first, so that the app can save its state; terminate it only if it does not quit */
static void close_apple_music(DWORD pid) {
    HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid);
    if (!h) return;
    EnumWindows(close_window, (LPARAM)pid);
    if (WaitForSingleObject(h, CLOSE_TIMEOUT_MS) != WAIT_OBJECT_0) {
        TerminateProcess(h, 0);
        WaitForSingleObject(h, 3000);
    }
    CloseHandle(h);
}

static int shell_open(const WCHAR *file) {
    return (INT_PTR)ShellExecuteW(NULL, L"open", file, NULL, NULL, SW_SHOWNORMAL) > 32;
}

static int launch_apple_music(void) {
    if (shell_open(AM_LAUNCH_URI) || shell_open(g_am.exe)) return 1;
    say(MB_ICONERROR, L"Non riesco ad avviare Apple Music.\nProva ad aprirla dal menu Start.");
    return 0;
}

/* ------------------------------------------------------------------------- */
/* NVIDIA driver profile                                                     */
/* ------------------------------------------------------------------------- */

static NvApi nv;

static const DWORD g_settings[] = { VRR_APP_OVERRIDE_ID, VRR_APP_OVERRIDE_REQUEST_STATE_ID };

/* Store apps are matched by executable or by package family name. Tools that only add the .exe
   can miss: Special K registers both for the same reason (SK_NvAPI_AddMicrosoftStoreAppToProfile).
   Neither name contains the version, so the profile survives Apple Music updates. */
typedef struct {
    WCHAR *name;
    DWORD flags;
} Identity;

static const Identity g_ids[] = { { AM_EXE, 0 }, { AM_FAMILY, NV_APP_IS_METRO } };

static NvStatus nv_open(NvSession *session) {
    typedef void *(__cdecl *Query)(DWORD);
    Query query;
    NvStatus r;

    if (!nv.dll) {
        nv.dll = LoadLibraryExW(L"nvapi64.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!nv.dll) return NVAPI_LIBRARY_NOT_FOUND;
        query = (Query)(void *)GetProcAddress(nv.dll, "nvapi_QueryInterface");
        if (!query) return NVAPI_LIBRARY_NOT_FOUND;
#define GET(field, id) if (!(nv.field = query(id))) return NVAPI_LIBRARY_NOT_FOUND
        GET(Initialize, ID_Initialize);
        GET(GetErrorMessage, ID_GetErrorMessage);
        GET(GetDriverAndBranchVersion, ID_GetDriverAndBranchVersion);
        GET(CreateSession, ID_DRS_CreateSession);
        GET(DestroySession, ID_DRS_DestroySession);
        GET(LoadSettings, ID_DRS_LoadSettings);
        GET(SaveSettings, ID_DRS_SaveSettings);
        GET(CreateProfile, ID_DRS_CreateProfile);
        GET(DeleteProfile, ID_DRS_DeleteProfile);
        GET(GetProfileInfo, ID_DRS_GetProfileInfo);
        GET(FindProfileByName, ID_DRS_FindProfileByName);
        GET(GetBaseProfile, ID_DRS_GetBaseProfile);
        GET(CreateApplication, ID_DRS_CreateApplication);
        GET(DeleteApplication, ID_DRS_DeleteApplication);
        GET(FindApplicationByName, ID_DRS_FindApplicationByName);
        GET(SetSetting, ID_DRS_SetSetting);
        GET(GetSetting, ID_DRS_GetSetting);
        GET(RestoreSetting, ID_DRS_RestoreProfileDefaultSetting);
#undef GET
        if ((r = nv.Initialize()) != NVAPI_OK) return r;
    }
    if ((r = nv.CreateSession(session)) != NVAPI_OK) return r;
    if ((r = nv.LoadSettings(*session)) != NVAPI_OK) nv.DestroySession(*session);
    return r;
}

/* The profile the driver applies to one of Apple Music's identities. On success g_entry is the
   matching entry. Entries tied to a full path are accepted only if the path is the current one:
   the folder name contains the version, so those stop working at every Apple Music update. */
static NvApplication g_entry;

static NvStatus find_entry(NvSession s, const WCHAR *what, NvProfile *profile) {
    static NvString name;
    name[0] = 0;
    append(name, NV_STR, L"%ls", what);
    memset(&g_entry, 0, sizeof(g_entry));
    g_entry.version = NV_APPLICATION_VER;
    return nv.FindApplicationByName(s, name, profile, &g_entry);
}

static NvStatus find_profile(NvSession s, const Identity *id, NvProfile *profile) {
    WCHAR path[ARRAYSIZE(g_am.exe)];
    NvStatus r;
    int i;

    if (!(id->flags & NV_APP_IS_METRO) && g_am.found) {
        /* NVAPI documents c:/dir/app.exe as the form that returns the profile really in use */
        for (i = 0; (path[i] = g_am.exe[i]) != 0; i++) if (path[i] == L'\\') path[i] = L'/';
        if (find_entry(s, path, profile) == NVAPI_OK) return NVAPI_OK;
    }
    r = find_entry(s, id->name, profile);
    if (r == NVAPI_OK && wcspbrk(g_entry.appName, L"/\\")) return NVAPI_EXECUTABLE_NOT_FOUND;
    return r == NVAPI_EXECUTABLE_PATH_IS_AMBIGUOUS ? NVAPI_EXECUTABLE_NOT_FOUND : r;
}

static NvStatus get_setting(NvSession s, NvProfile p, DWORD id, NvSetting *out) {
    memset(out, 0, sizeof(*out));
    out->version = NV_SETTING_VER;
    return nv.GetSetting(s, p, id, out);
}

static NvStatus set_setting(NvSession s, NvProfile p, DWORD id, DWORD value) {
    static NvSetting st;
    memset(&st, 0, sizeof(st));
    st.version = NV_SETTING_VER;
    st.id = id;
    st.current.u32 = value;
    return nv.SetSetting(s, p, &st);
}

/* 1 if G-SYNC is forced off for this identity */
static int identity_is_off(NvSession s, const Identity *id) {
    static NvSetting st;
    NvProfile p;
    size_t i;
    if (find_profile(s, id, &p) != NVAPI_OK) return 0;
    for (i = 0; i < ARRAYSIZE(g_settings); i++) {
        if (get_setting(s, p, g_settings[i], &st) != NVAPI_OK || st.current.u32 != VRR_FORCE_OFF) return 0;
    }
    return 1;
}

static int all_identities_off(NvSession s) {
    size_t i;
    for (i = 0; i < ARRAYSIZE(g_ids); i++) if (!identity_is_off(s, &g_ids[i])) return 0;
    return 1;
}

/* Exit code of the elevated copy: step in the high word, -NvStatus (or Win32 error) in the low one */
static DWORD failure(int step, int code) {
    return ((DWORD)step << 16) | (DWORD)((code < 0 ? -code : code) & 0xFFFF);
}

/* A profile that is not ours (made with the NVIDIA app, for example): remember what it said, so
   that --undo can put it back. Value name: "<setting id>|<profile name>". Never overwrites. */
static LONG backup_setting(NvSession s, NvProfile p, const WCHAR *profile_name, DWORD id) {
    static NvSetting st;
    WCHAR value[NV_STR + 16] = L"", data[16] = L"default";
    HKEY key;
    LONG r;

    if (get_setting(s, p, id, &st) == NVAPI_OK && st.location == 0 && !st.isCurrentPredefined) {
        data[0] = 0;
        append(data, ARRAYSIZE(data), L"%lu", st.current.u32);
    }
    append(value, ARRAYSIZE(value), L"%08lX|%ls", id, profile_name);
    r = RegCreateKeyExW(HKEY_LOCAL_MACHINE, BACKUP_KEY, 0, NULL, 0, KEY_READ | KEY_WRITE, NULL, &key, NULL);
    if (r != ERROR_SUCCESS) return r;
    if (RegQueryValueExW(key, value, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {
        r = RegSetValueExW(key, value, 0, REG_SZ, (BYTE *)data, (DWORD)(wcslen(data) + 1) * sizeof(WCHAR));
    }
    RegCloseKey(key);
    return r;
}

/* Get our own profile, creating it if needed */
static NvStatus own_profile(NvSession s, NvProfile *p) {
    static NvProfileInfo info;
    static NvString name = PROFILE_NAME;
    if (nv.FindProfileByName(s, name, p) == NVAPI_OK) return NVAPI_OK;
    memset(&info, 0, sizeof(info));
    info.version = NV_PROFILE_VER;
    append(info.name, NV_STR, L"%ls", PROFILE_NAME);
    return nv.CreateProfile(s, &info, p);
}

static NvStatus profile_info(NvSession s, NvProfile p, NvProfileInfo *info) {
    memset(info, 0, sizeof(*info));
    info->version = NV_PROFILE_VER;
    return nv.GetProfileInfo(s, p, info);
}

/* The global profile, by handle or by name: settings written there would hit every program */
static int is_global_profile(NvSession s, NvProfile p) {
    static NvProfileInfo a, b;
    NvProfile base;
    if (nv.GetBaseProfile(s, &base) != NVAPI_OK) return 0;
    return p == base || (profile_info(s, p, &a) == NVAPI_OK && profile_info(s, base, &b) == NVAPI_OK &&
                         _wcsicmp(a.name, b.name) == 0);
}

/* Elevated: force G-SYNC off for every identity of Apple Music. Returns the exit code. */
static DWORD do_apply(void) {
    static NvProfileInfo info;
    static NvApplication app;
    NvSession s;
    NvProfile p;
    NvStatus r;
    size_t i, k;
    int off;

    if ((r = nv_open(&s)) != NVAPI_OK) return failure(STEP_INIT, r);

    for (i = 0; i < ARRAYSIZE(g_ids); i++) {
        int found;
        r = find_profile(s, &g_ids[i], &p);
        found = r == NVAPI_OK;
        if (!found && r != NVAPI_EXECUTABLE_NOT_FOUND) return failure(STEP_PROFILE, r);
        if (found && is_global_profile(s, p)) {
            /* Orphan entry: move it to a profile of its own */
            if ((r = nv.DeleteApplication(s, p, g_entry.appName)) != NVAPI_OK) return failure(STEP_APP, r);
            found = 0;
        }
        if (!found) {
            if ((r = own_profile(s, &p)) != NVAPI_OK) return failure(STEP_PROFILE, r);
            memset(&app, 0, sizeof(app));
            app.version = NV_APPLICATION_VER;
            app.flags = g_ids[i].flags;
            append(app.appName, NV_STR, L"%ls", g_ids[i].name);
            append(app.friendlyName, NV_STR, L"Apple Music");
            if ((r = nv.CreateApplication(s, p, &app)) != NVAPI_OK) return failure(STEP_APP, r);
        }
        if ((r = profile_info(s, p, &info)) != NVAPI_OK) return failure(STEP_PROFILE, r);
        for (k = 0; k < ARRAYSIZE(g_settings); k++) {
            if (_wcsicmp(info.name, PROFILE_NAME) != 0) {
                LONG e = backup_setting(s, p, info.name, g_settings[k]);
                if (e != ERROR_SUCCESS) return failure(STEP_BACKUP, e);
            }
            if ((r = set_setting(s, p, g_settings[k], VRR_FORCE_OFF)) != NVAPI_OK) return failure(STEP_SETTING, r);
        }
    }
    if ((r = nv.SaveSettings(s)) != NVAPI_OK) return failure(STEP_SAVE, r);
    nv.DestroySession(s);

    /* Read everything back from the driver instead of trusting the calls above */
    if ((r = nv_open(&s)) != NVAPI_OK) return failure(STEP_VERIFY, r);
    off = all_identities_off(s);
    nv.DestroySession(s);
    return off ? 0 : failure(STEP_VERIFY, 0);
}

/* Elevated: delete our profile and put back what we changed in other profiles */
static DWORD do_undo(void) {
    static NvString name = PROFILE_NAME;
    static WCHAR value[NV_STR + 16];
    WCHAR data[16];
    NvSession s;
    NvProfile p;
    NvStatus r;
    HKEY key;
    DWORD i;

    if ((r = nv_open(&s)) != NVAPI_OK) return failure(STEP_INIT, r);
    if (nv.FindProfileByName(s, name, &p) == NVAPI_OK &&
        (r = nv.DeleteProfile(s, p)) != NVAPI_OK) return failure(STEP_PROFILE, r);

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, BACKUP_KEY, 0, KEY_READ, &key) == ERROR_SUCCESS) {
        for (i = 0;; i++) {
            DWORD n = ARRAYSIZE(value), size = sizeof(data), id;
            WCHAR *profile;
            if (RegEnumValueW(key, i, value, &n, NULL, NULL, (BYTE *)data, &size) != ERROR_SUCCESS) break;
            id = wcstoul(value, &profile, 16);
            if (*profile != L'|') continue;
            /* The user may have deleted that profile in the meantime: nothing to restore then */
            memmove(value, profile + 1, (wcslen(profile + 1) + 1) * sizeof(WCHAR));
            if (nv.FindProfileByName(s, value, &p) != NVAPI_OK) continue;
            r = _wcsicmp(data, L"default") == 0 ? nv.RestoreSetting(s, p, id)
                                                : set_setting(s, p, id, wcstoul(data, NULL, 10));
            if (r != NVAPI_OK && r != NVAPI_SETTING_NOT_FOUND) {
                RegCloseKey(key);
                return failure(STEP_SETTING, r);
            }
        }
        RegCloseKey(key);
    }
    if ((r = nv.SaveSettings(s)) != NVAPI_OK) return failure(STEP_SAVE, r);
    nv.DestroySession(s);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Waffle-Musik");
    return 0;
}

/* Run "<ourselves> <option>" as administrator. 1 = done, 0 = failed or refused (already reported) */
static int run_elevated(const WCHAR *option) {
    static const WCHAR *steps[] = {
        L"errore inatteso", L"apertura del driver", L"creazione del profilo",
        L"aggiunta di Apple Music al profilo", L"modifica di G-SYNC", L"salvataggio nel driver",
        L"verifica dopo il salvataggio", L"copia di sicurezza delle impostazioni precedenti"
    };
    WCHAR self[MAX_PATH * 2], args[64] = L"", msg[1024] = L"";
    SHELLEXECUTEINFOW ei = { .cbSize = sizeof(ei) };
    char text[64] = "";
    DWORD code = 1, step;

    if (!GetModuleFileNameW(NULL, self, ARRAYSIZE(self))) return 0;
    append(args, ARRAYSIZE(args), L"%ls%ls", option, g_quiet ? L" --quiet" : L"");
    ei.fMask = SEE_MASK_NOCLOSEPROCESS;
    ei.lpVerb = L"runas";
    ei.lpFile = self;
    ei.lpParameters = args;
    ei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&ei) || !ei.hProcess) {
        if (GetLastError() == ERROR_CANCELLED) {
            say(MB_ICONWARNING, L"Permesso di amministratore negato: le impostazioni del driver NVIDIA non sono "
                                L"state toccate.");
        } else {
            append(msg, ARRAYSIZE(msg), L"Non riesco a chiedere i permessi di amministratore (errore %lu).", GetLastError());
            say(MB_ICONERROR, msg);
        }
        return 0;
    }
    WaitForSingleObject(ei.hProcess, INFINITE);
    GetExitCodeProcess(ei.hProcess, &code);
    CloseHandle(ei.hProcess);
    if (code == 0) return 1;

    step = code >> 16;
    if (step >= ARRAYSIZE(steps)) step = 0;
    if (nv.GetErrorMessage && step != STEP_BACKUP) nv.GetErrorMessage(-(int)(code & 0xFFFF), text);
    append(msg, ARRAYSIZE(msg), L"Il driver NVIDIA non ha accettato la modifica.\n\nPassaggio: %ls\nCodice: %lu %hs\n\n"
                                L"In alternativa puoi usare la modalità web (vedi " CONFIG_NAME L": mode=web).",
           steps[step], code & 0xFFFF, text);
    say(MB_ICONERROR, msg);
    return 0;
}

static int run_driver_mode(void) {
    NvSession s;
    NvStatus r = nv_open(&s);
    DWORD pid;
    int off;

    if (r != NVAPI_OK) {
        say(MB_ICONWARNING, L"Driver NVIDIA non trovato: la modalità \"driver\" funziona solo con schede GeForce.\n\n"
                            L"Apro Apple Music senza modifiche. Se sfarfalla, usa la modalità web: crea "
                            CONFIG_NAME L" accanto a Waffle-Musik.exe e scrivici mode=web");
        return launch_apple_music();
    }
    off = all_identities_off(s);
    nv.DestroySession(s);

    if (!off && run_elevated(L"--apply") && (pid = running_pid()) != 0) {
        /* The driver reads a profile when the process starts */
        if (say(MB_YESNO | MB_ICONQUESTION, L"G-SYNC è stato disattivato per Apple Music, ma l'app è già aperta e "
                                            L"va riavviata perché abbia effetto.\n\nLa riavvio adesso?") == IDYES) {
            close_apple_music(pid);
        }
    }
    return launch_apple_music();
}

/* ------------------------------------------------------------------------- */
/* Web mode                                                                  */
/* ------------------------------------------------------------------------- */

static int find_browser(WCHAR *path, DWORD cap) {
    static const WCHAR *names[] = { L"msedge.exe", L"chrome.exe" };
    static HKEY roots[2];
    size_t i, k;
    roots[0] = HKEY_CURRENT_USER;
    roots[1] = HKEY_LOCAL_MACHINE;
    for (i = 0; i < ARRAYSIZE(names); i++) {
        for (k = 0; k < ARRAYSIZE(roots); k++) {
            WCHAR key[160] = L"";
            DWORD size = cap * sizeof(WCHAR);
            append(key, ARRAYSIZE(key), L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\%ls", names[i]);
            if (RegGetValueW(roots[k], key, NULL, RRF_RT_REG_SZ, NULL, path, &size) == ERROR_SUCCESS &&
                GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) return 1;
        }
    }
    return 0;
}

static int run_web_mode(const WCHAR *extra) {
    WCHAR browser[MAX_PATH * 2], data[MAX_PATH * 2], cmd[4096] = L"";
    STARTUPINFOW si = { .cb = sizeof(si) };
    PROCESS_INFORMATION pi;
    DWORD n;

    if (!find_browser(browser, ARRAYSIZE(browser))) {
        say(MB_ICONERROR, L"Non trovo né Microsoft Edge né Google Chrome: la modalità web ne ha bisogno.");
        return 0;
    }
    n = GetEnvironmentVariableW(L"LOCALAPPDATA", data, ARRAYSIZE(data));
    if (!n || n >= ARRAYSIZE(data)) return 0;

    /* A separate data folder is what makes the switch work: without it, an Edge that is already
       open would just receive the address and ignore every switch. */
    append(cmd, ARRAYSIZE(cmd), L"\"%ls\" --app=" WEB_URL L" --user-data-dir=\"%ls\\Waffle-Musik\\web\" "
                                L"--no-first-run --no-default-browser-check " WEB_FLAG L"%ls", browser, data, extra);
    if (!CreateProcessW(browser, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        say(MB_ICONERROR, L"Non riesco ad avviare il browser.");
        return 0;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Status, configuration, entry point                                        */
/* ------------------------------------------------------------------------- */

static void show_status(int mode, const WCHAR *source) {
    static WCHAR msg[8192];
    static NvProfileInfo info;
    static NvSetting st;
    static const WCHAR *values[] = { L"consentito", L"forzato spento", L"non consentito", L"ULMB", L"frequenza fissa" };
    WCHAR browser[MAX_PATH * 2];
    char branch[64] = "";
    NvSession s;
    NvStatus r;
    DWORD ver = 0;
    size_t i, k;

    append(msg, ARRAYSIZE(msg), L"Modalità: %ls (%ls)\n\n", mode == MODE_WEB ? L"web" : L"driver", source);
    if (g_am.found) append(msg, ARRAYSIZE(msg), L"Apple Music: %ls, %ls\n%ls\n\n", g_am.version,
                           running_pid() ? L"aperta" : L"chiusa", g_am.exe);
    else append(msg, ARRAYSIZE(msg), L"Apple Music: non installata\n\n");

    if ((r = nv_open(&s)) != NVAPI_OK) {
        append(msg, ARRAYSIZE(msg), L"Driver NVIDIA: non disponibile (%d)\n", r);
    } else {
        nv.GetDriverAndBranchVersion(&ver, branch);
        append(msg, ARRAYSIZE(msg), L"Driver NVIDIA: %lu.%02lu\n", ver / 100, ver % 100);
        for (i = 0; i < ARRAYSIZE(g_ids); i++) {
            NvProfile p;
            append(msg, ARRAYSIZE(msg), L"\n%ls\n", g_ids[i].name);
            if (find_profile(s, &g_ids[i], &p) != NVAPI_OK) {
                append(msg, ARRAYSIZE(msg), L"   nessun profilo: vale l'impostazione globale\n");
                continue;
            }
            profile_info(s, p, &info);
            append(msg, ARRAYSIZE(msg), L"   profilo: %ls\n", info.name);
            for (k = 0; k < ARRAYSIZE(g_settings); k++) {
                append(msg, ARRAYSIZE(msg), L"   G-SYNC %ls: ", k ? L"richiesto dall'app" : L"nel driver");
                if (get_setting(s, p, g_settings[k], &st) != NVAPI_OK) append(msg, ARRAYSIZE(msg), L"non impostato\n");
                else if (st.current.u32 < ARRAYSIZE(values)) append(msg, ARRAYSIZE(msg), L"%ls\n", values[st.current.u32]);
                else append(msg, ARRAYSIZE(msg), L"0x%lX\n", st.current.u32);
            }
        }
        append(msg, ARRAYSIZE(msg), L"\nG-SYNC spento per Apple Music: %ls\n", all_identities_off(s) ? L"SÌ" : L"NO");
        nv.DestroySession(s);
    }
    append(msg, ARRAYSIZE(msg), L"\nBrowser per la modalità web: %ls",
           find_browser(browser, ARRAYSIZE(browser)) ? browser : L"nessuno");
    say(MB_ICONINFORMATION, msg);
}

static int parse_mode(const WCHAR *v) {
    if (_wcsicmp(v, L"driver") == 0) return MODE_DRIVER;
    if (_wcsicmp(v, L"web") == 0) return MODE_WEB;
    return 0;
}

/* "mode=" from Waffle-Musik.ini next to the exe. 0 = not there, -1 = not a mode (copied to bad).
   Plain key=value lines, no [section] needed, so the Windows profile API cannot be used. */
static int read_config(WCHAR *bad, size_t cap) {
    static BYTE raw[4096];
    static WCHAR text[4097];
    WCHAR path[MAX_PATH * 2], key[64], value[64], *p, *next;
    size_t n, i, len = 0;
    FILE *f;
    int mode = 0;

    if (!GetModuleFileNameW(NULL, path, ARRAYSIZE(path)) || !(p = wcsrchr(path, L'\\'))) return 0;
    p[1] = 0;
    append(path, ARRAYSIZE(path), CONFIG_NAME);
    if (!(f = _wfopen(path, L"rb"))) return 0;
    n = fread(raw, 1, sizeof(raw), f);
    fclose(f);

    /* Notepad may save UTF-16 LE or UTF-8 with a BOM; only ASCII matters here */
    if (n >= 2 && raw[0] == 0xFF && raw[1] == 0xFE) {
        for (i = 2; i + 1 < n; i += 2) text[len++] = (WCHAR)(raw[i] | raw[i + 1] << 8);
    } else {
        for (i = (n >= 3 && raw[0] == 0xEF && raw[1] == 0xBB) ? 3 : 0; i < n; i++) text[len++] = raw[i];
    }
    text[len] = 0;

    for (p = text; p; p = next) {
        if ((next = wcschr(p, L'\n')) != NULL) *next++ = 0;
        if (swscanf(p, L" %63l[^=;# \t] = %63ls", key, value) != 2 || _wcsicmp(key, L"mode") != 0) continue;
        mode = parse_mode(value);
        if (!mode) {
            bad[0] = 0;
            append(bad, cap, L"%ls", value);
            mode = -1;
        }
    }
    return mode;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmdline, int show) {
    WCHAR extra[2048] = L"", bad[64] = L"", msg[256] = L"";
    const WCHAR *source = L"predefinita";
    int argc = 0, i, mode, status = 0, undo = 0, apply = 0, cli = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    (void)inst; (void)prev; (void)cmdline; (void)show;

    for (i = 1; argv && i < argc; i++) {
        if (_wcsicmp(argv[i], L"--status") == 0) status = 1;
        else if (_wcsicmp(argv[i], L"--undo") == 0) undo = 1;
        else if (_wcsicmp(argv[i], L"--quiet") == 0) g_quiet = 1;
        else if (_wcsicmp(argv[i], L"--apply") == 0) apply = 1;            /* internal, elevated */
        else if (_wcsicmp(argv[i], L"--undo-elevated") == 0) apply = 2;    /* internal, elevated */
        else if (_wcsnicmp(argv[i], L"--mode=", 7) == 0) {
            cli = parse_mode(argv[i] + 7);
            if (!cli) append(bad, ARRAYSIZE(bad), L"%ls", argv[i] + 7);
        } else if (!wcschr(argv[i], L'"')) append(extra, ARRAYSIZE(extra), L" \"%ls\"", argv[i]);
    }
    find_apple_music();
    if (apply) return (int)(apply == 1 ? do_apply() : do_undo());

    mode = MODE_DRIVER;
    if (cli) {
        mode = cli;
        source = L"riga di comando";
    } else if (!bad[0]) {
        int cfg = read_config(bad, ARRAYSIZE(bad));
        if (cfg > 0) {
            mode = cfg;
            source = CONFIG_NAME;
        }
    }
    if (bad[0]) {
        append(msg, ARRAYSIZE(msg), L"Modalità \"%ls\" sconosciuta: quelle valide sono driver e web.\nUso \"driver\".", bad);
        say(MB_ICONWARNING, msg);
    }

    if (status) {
        show_status(mode, source);
        return 0;
    }
    if (undo) {
        NvSession s;
        if (nv_open(&s) != NVAPI_OK) {
            say(MB_ICONINFORMATION, L"Driver NVIDIA non trovato: non c'è niente da annullare.");
            return 0;
        }
        nv.DestroySession(s);
        if (!run_elevated(L"--undo-elevated")) return 1;
        say(MB_ICONINFORMATION, L"Fatto: le impostazioni G-SYNC di Apple Music sono tornate come prima di Waffle-Musik.");
        return 0;
    }
    if (mode == MODE_WEB) return run_web_mode(extra) ? 0 : 1;
    if (!g_am.found) {
        say(MB_ICONERROR, L"Apple Music non è installata per questo utente.\n\n"
                          L"Installala dal Microsoft Store, oppure usa la modalità web (mode=web in " CONFIG_NAME L").");
        return 1;
    }
    return run_driver_mode() ? 0 : 1;
}
