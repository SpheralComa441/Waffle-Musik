// Fake nvapi64.dll for tests/run.sh. Compiled against NVIDIA's official headers, so it checks that
// src/nvdrs.h has the right ids, layouts and versions. The "driver database" is a text file:
//   P|<profile>|<predefined>    A|<profile>|<app>|<isMetro>    S|<profile>|<id hex>|<value>
// Like the real driver, it refuses to save unless the caller is "elevated" (recognised here by the
// internal --apply / --undo-elevated options).
#include <windows.h>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

// nvapi.h uses Microsoft's SAL annotations, which MinGW does not define
#define __success(x)
#define __in
#define __out
#define __inout
#define __in_opt
#define __out_opt
#define __inout_opt
#define __in_ecount(n)
#define __in_bcount(n)
#define __out_ecount_opt(n)
#define __out_ecount_full_opt(n)
#define __inout_ecount(n)
#define __inout_ecount_full(n)
#define __inout_ecount_part_opt(n, m)
#include "nvapi.h"
#include "NvApiDriverSettings.h"
#include "nvapi_interface.h"

typedef std::wstring W;
struct App { W name; bool metro; };
struct Prof { W name; bool predefined; std::vector<App> apps; std::map<NvU32, NvU32> settings; };
struct Session { std::vector<Prof *> profs; };

static std::string narrow(const W &w) { std::string s; for (wchar_t c : w) s += (char)c; return s; }
static W widen(const std::string &s) { return W(s.begin(), s.end()); }
static W lower(W w) { for (auto &c : w) c = c == L'\\' ? L'/' : (wchar_t)towlower(c); return w; }
static W str(const NvU16 *s) { return W((const wchar_t *)s); }
static void put(NvU16 *dst, const W &s) { memcpy(dst, s.c_str(), (s.size() + 1) * 2); }
static const char *db() { return "C:\\mock\\drs.txt"; }

static NvAPI_Status __cdecl Ok() { return NVAPI_OK; }
static NvAPI_Status __cdecl Err(NvAPI_Status s, char *out) { sprintf(out, "MOCK_%d", (int)s); return NVAPI_OK; }
static NvAPI_Status __cdecl Ver(NvU32 *v, char *b) { *v = 62124; strcpy(b, "r620_00"); return NVAPI_OK; }
static NvAPI_Status __cdecl Create(Session **s) { *s = new Session; return NVAPI_OK; }
static NvAPI_Status __cdecl Destroy(Session *s) { delete s; return NVAPI_OK; }

static Prof *byName(Session *s, const W &n) {
    for (Prof *p : s->profs) if (lower(p->name) == lower(n)) return p;
    return nullptr;
}
static NvAPI_Status __cdecl Load(Session *s) {
    std::ifstream f(db());
    std::string line;
    while (std::getline(f, line)) {
        std::vector<std::string> c;
        std::stringstream ss(line);
        for (std::string t; std::getline(ss, t, '|');) c.push_back(t);
        if (c.size() < 3) continue;
        if (c[0] == "P") { s->profs.push_back(new Prof{widen(c[1]), c[2] == "1", {}, {}}); continue; }
        Prof *p = byName(s, widen(c[1]));
        if (c[0] == "A") p->apps.push_back({widen(c[2]), c.size() > 3 && c[3] == "1"});
        else p->settings[strtoul(c[2].c_str(), 0, 16)] = strtoul(c[3].c_str(), 0, 10);
    }
    return NVAPI_OK;
}
static NvAPI_Status __cdecl Save(Session *s) {
    W cmd = GetCommandLineW();
    if (cmd.find(L"--apply") == W::npos && cmd.find(L"--undo-elevated") == W::npos) return NVAPI_INVALID_USER_PRIVILEGE;
    if (GetFileAttributesA("C:\\mock\\fail-save") != INVALID_FILE_ATTRIBUTES) return NVAPI_ACCESS_DENIED;
    std::ofstream f(db(), std::ios::binary);
    for (Prof *p : s->profs) {
        f << "P|" << narrow(p->name) << "|" << p->predefined << "\n";
        for (auto &a : p->apps) f << "A|" << narrow(p->name) << "|" << narrow(a.name) << "|" << a.metro << "\n";
        for (auto &e : p->settings) { char b[64]; sprintf(b, "%08X|%u", e.first, e.second); f << "S|" << narrow(p->name) << "|" << b << "\n"; }
    }
    return NVAPI_OK;
}
static NvAPI_Status __cdecl FindProfile(Session *s, NvU16 *n, Prof **p) {
    return (*p = byName(s, str(n))) ? NVAPI_OK : NVAPI_PROFILE_NOT_FOUND;
}
static NvAPI_Status __cdecl Base(Session *s, Prof **p) { return (*p = byName(s, L"Base Profile")) ? NVAPI_OK : NVAPI_ERROR; }
static NvAPI_Status __cdecl CreateProfile(Session *s, NVDRS_PROFILE *i, Prof **p) {
    if (i->version != NVDRS_PROFILE_VER) return NVAPI_INCOMPATIBLE_STRUCT_VERSION;
    if (!i->profileName[0]) return NVAPI_PROFILE_NAME_EMPTY;
    if (byName(s, str(i->profileName))) return NVAPI_PROFILE_NAME_IN_USE;
    s->profs.push_back(*p = new Prof{str(i->profileName), false, {}, {}});
    return NVAPI_OK;
}
static NvAPI_Status __cdecl DeleteProfile(Session *s, Prof *p) {
    for (size_t i = 0; i < s->profs.size(); i++) if (s->profs[i] == p) { s->profs.erase(s->profs.begin() + i); return NVAPI_OK; }
    return NVAPI_PROFILE_NOT_FOUND;
}
static NvAPI_Status __cdecl Info(Session *, Prof *p, NVDRS_PROFILE *i) {
    if (i->version != NVDRS_PROFILE_VER) return NVAPI_INCOMPATIBLE_STRUCT_VERSION;
    put(i->profileName, p->name);
    i->isPredefined = p->predefined;
    i->numOfApps = p->apps.size();
    i->numOfSettings = p->settings.size();
    return NVAPI_OK;
}
// A full path matches its own entry or one with the bare file name; a bare name also finds entries
// with a path, and is ambiguous when there are several.
static NvAPI_Status __cdecl FindApp(Session *s, NvU16 *n, Prof **out, NVDRS_APPLICATION *a) {
    if (a->version != NVDRS_APPLICATION_VER) return NVAPI_INCOMPATIBLE_STRUCT_VERSION;
    W q = lower(str(n));
    bool full = q.find(L'/') != W::npos;
    W file = full ? q.substr(q.rfind(L'/') + 1) : q;
    Prof *hit = nullptr; App *app = nullptr;
    int partial = 0;
    for (Prof *p : s->profs) for (App &e : p->apps) if (lower(e.name) == q) { hit = p; app = &e; }
    if (!hit) for (Prof *p : s->profs) for (App &e : p->apps) {
        W l = lower(e.name);
        bool pathEntry = l.find(L'/') != W::npos;
        if (full ? l == file : pathEntry && l.substr(l.rfind(L'/') + 1) == q) { hit = p; app = &e; partial++; }
    }
    if (!hit) return NVAPI_EXECUTABLE_NOT_FOUND;
    if (!full && partial > 1) return NVAPI_EXECUTABLE_PATH_IS_AMBIGUOUS;
    *out = hit;
    put(a->appName, app->name);
    a->isMetro = app->metro;
    return NVAPI_OK;
}
static NvAPI_Status __cdecl CreateApp(Session *s, Prof *p, NVDRS_APPLICATION *a) {
    if (a->version != NVDRS_APPLICATION_VER) return NVAPI_INCOMPATIBLE_STRUCT_VERSION;
    for (Prof *o : s->profs) for (App &e : o->apps) if (lower(e.name) == lower(str(a->appName))) return NVAPI_EXECUTABLE_ALREADY_IN_USE;
    p->apps.push_back({str(a->appName), a->isMetro != 0});
    return NVAPI_OK;
}
static NvAPI_Status __cdecl DeleteApp(Session *, Prof *p, NvU16 *n) {
    for (size_t i = 0; i < p->apps.size(); i++) if (lower(p->apps[i].name) == lower(str(n))) { p->apps.erase(p->apps.begin() + i); return NVAPI_OK; }
    return NVAPI_EXECUTABLE_NOT_FOUND;
}
static bool known(NvU32 id) { return id == VRR_APP_OVERRIDE_ID || id == VRR_APP_OVERRIDE_REQUEST_STATE_ID; }
static NvAPI_Status __cdecl Set(Session *, Prof *p, NVDRS_SETTING *v) {
    if (v->version != NVDRS_SETTING_VER) return NVAPI_INCOMPATIBLE_STRUCT_VERSION;
    if (!known(v->settingId) || v->settingType != NVDRS_DWORD_TYPE) return NVAPI_SETTING_NOT_FOUND;
    p->settings[v->settingId] = v->u32CurrentValue;
    return NVAPI_OK;
}
static NvAPI_Status __cdecl Get(Session *, Prof *p, NvU32 id, NVDRS_SETTING *v) {
    if (v->version != NVDRS_SETTING_VER) return NVAPI_INCOMPATIBLE_STRUCT_VERSION;
    if (!p->settings.count(id)) return NVAPI_SETTING_NOT_FOUND;
    v->settingId = id;
    v->settingLocation = NVDRS_CURRENT_PROFILE_LOCATION;
    v->u32CurrentValue = p->settings[id];
    return NVAPI_OK;
}
static NvAPI_Status __cdecl Restore(Session *, Prof *p, NvU32 id) { return p->settings.erase(id) ? NVAPI_OK : NVAPI_SETTING_NOT_FOUND; }

extern "C" __declspec(dllexport) void *__cdecl nvapi_QueryInterface(NvU32 id) {
    static const struct { const char *name; void *fn; } table[] = {
        {"NvAPI_Initialize", (void *)Ok}, {"NvAPI_GetErrorMessage", (void *)Err},
        {"NvAPI_SYS_GetDriverAndBranchVersion", (void *)Ver}, {"NvAPI_DRS_CreateSession", (void *)Create},
        {"NvAPI_DRS_DestroySession", (void *)Destroy}, {"NvAPI_DRS_LoadSettings", (void *)Load},
        {"NvAPI_DRS_SaveSettings", (void *)Save}, {"NvAPI_DRS_CreateProfile", (void *)CreateProfile},
        {"NvAPI_DRS_DeleteProfile", (void *)DeleteProfile}, {"NvAPI_DRS_GetProfileInfo", (void *)Info},
        {"NvAPI_DRS_FindProfileByName", (void *)FindProfile}, {"NvAPI_DRS_GetBaseProfile", (void *)Base},
        {"NvAPI_DRS_CreateApplication", (void *)CreateApp}, {"NvAPI_DRS_DeleteApplication", (void *)DeleteApp},
        {"NvAPI_DRS_FindApplicationByName", (void *)FindApp}, {"NvAPI_DRS_SetSetting", (void *)Set},
        {"NvAPI_DRS_GetSetting", (void *)Get}, {"NvAPI_DRS_RestoreProfileDefaultSetting", (void *)Restore},
    };
    // Ids come from NVIDIA's own table, not from src/nvdrs.h
    for (auto &i : nvapi_interface_table) if (i.id == id)
        for (auto &t : table) if (!strcmp(t.name, i.func)) return t.fn;
    return nullptr;
}
