/*
 * The few NVAPI "driver settings" (DRS) definitions Waffle-Musik needs.
 *
 * Declared by hand so that building does not require NVIDIA's SDK. Names, layouts, ids and
 * values are those of the public headers: https://github.com/NVIDIA/nvapi (nvapi.h,
 * nvapi_interface.h, NvApiDriverSettings.h). tests/mock_nvapi.cpp is compiled against the
 * official headers and rejects any structure whose size or version does not match.
 */
#ifndef WAFFLE_NVDRS_H
#define WAFFLE_NVDRS_H

#include <windows.h>

typedef int NvStatus;
typedef struct NvSession__ *NvSession;
typedef struct NvProfile__ *NvProfile;

#define NV_STR 2048
typedef WCHAR NvString[NV_STR];

#define NVAPI_OK                       0
#define NVAPI_LIBRARY_NOT_FOUND       (-2)
#define NVAPI_SETTING_NOT_FOUND       (-160)
#define NVAPI_EXECUTABLE_NOT_FOUND    (-166)
#define NVAPI_EXECUTABLE_PATH_IS_AMBIGUOUS (-182)

#pragma pack(push, 4)
typedef union {
    DWORD u32;
    BYTE raw[4 + 4096];                 /* largest member of the SDK union: NVDRS_BINARY_SETTING */
} NvValue;

typedef struct {
    DWORD version;
    NvString name;
    DWORD id;
    DWORD type;                         /* 0 = DWORD */
    DWORD location;                     /* 0 = set in this very profile */
    DWORD isCurrentPredefined;          /* 0 = value chosen by the user */
    DWORD isPredefinedValid;
    NvValue predefined;
    NvValue current;
} NvSetting;

typedef struct {
    DWORD version;
    DWORD isPredefined;
    NvString appName;
    NvString friendlyName;
    NvString launcher;
    NvString fileInFolder;
    DWORD flags;                        /* bit 0 = isMetro (Store package), bit 1 = isCommandLine */
    NvString commandLine;
} NvApplication;

typedef struct {
    DWORD version;
    NvString name;
    DWORD gpuSupport;
    DWORD isPredefined;
    DWORD numOfApps;
    DWORD numOfSettings;
} NvProfileInfo;
#pragma pack(pop)

#define NV_VERSION(type, v)  ((DWORD)(sizeof(type) | ((v) << 16)))
#define NV_SETTING_VER       NV_VERSION(NvSetting, 1)
#define NV_APPLICATION_VER   NV_VERSION(NvApplication, 4)
#define NV_PROFILE_VER       NV_VERSION(NvProfileInfo, 1)
#define NV_APP_IS_METRO      1u

/* "G-SYNC" per application: what the driver allows, and what the application asks for */
#define VRR_APP_OVERRIDE_ID                0x10A879CFu
#define VRR_APP_OVERRIDE_REQUEST_STATE_ID  0x10A879ACu
#define VRR_FORCE_OFF                      1u

/* nvapi_QueryInterface ids (nvapi_interface.h) */
#define ID_Initialize                    0x0150e828u
#define ID_GetErrorMessage               0x6c2d048cu
#define ID_GetDriverAndBranchVersion     0x2926aaadu
#define ID_DRS_CreateSession             0x0694d52eu
#define ID_DRS_DestroySession            0xdad9cff8u
#define ID_DRS_LoadSettings              0x375dbd6bu
#define ID_DRS_SaveSettings              0xfcbc7e14u
#define ID_DRS_CreateProfile             0xcc176068u
#define ID_DRS_DeleteProfile             0x17093206u
#define ID_DRS_GetProfileInfo            0x61cd6fd6u
#define ID_DRS_FindProfileByName         0x7e4a9a0bu
#define ID_DRS_GetBaseProfile            0xda8466a0u
#define ID_DRS_CreateApplication         0x4347a9deu
#define ID_DRS_DeleteApplication         0x2c694bc6u
#define ID_DRS_FindApplicationByName     0xeee566b2u
#define ID_DRS_SetSetting                0x577dd202u
#define ID_DRS_GetSetting                0x73bf8338u
#define ID_DRS_RestoreProfileDefaultSetting 0x53f0381eu

typedef struct {
    HMODULE dll;
    NvStatus (__cdecl *Initialize)(void);
    NvStatus (__cdecl *GetErrorMessage)(NvStatus, char *);
    NvStatus (__cdecl *GetDriverAndBranchVersion)(DWORD *, char *);
    NvStatus (__cdecl *CreateSession)(NvSession *);
    NvStatus (__cdecl *DestroySession)(NvSession);
    NvStatus (__cdecl *LoadSettings)(NvSession);
    NvStatus (__cdecl *SaveSettings)(NvSession);
    NvStatus (__cdecl *CreateProfile)(NvSession, NvProfileInfo *, NvProfile *);
    NvStatus (__cdecl *DeleteProfile)(NvSession, NvProfile);
    NvStatus (__cdecl *GetProfileInfo)(NvSession, NvProfile, NvProfileInfo *);
    NvStatus (__cdecl *FindProfileByName)(NvSession, WCHAR *, NvProfile *);
    NvStatus (__cdecl *GetBaseProfile)(NvSession, NvProfile *);
    NvStatus (__cdecl *CreateApplication)(NvSession, NvProfile, NvApplication *);
    NvStatus (__cdecl *DeleteApplication)(NvSession, NvProfile, WCHAR *);
    NvStatus (__cdecl *FindApplicationByName)(NvSession, WCHAR *, NvProfile *, NvApplication *);
    NvStatus (__cdecl *SetSetting)(NvSession, NvProfile, NvSetting *);
    NvStatus (__cdecl *GetSetting)(NvSession, NvProfile, DWORD, NvSetting *);
    NvStatus (__cdecl *RestoreSetting)(NvSession, NvProfile, DWORD);
} NvApi;

#endif
