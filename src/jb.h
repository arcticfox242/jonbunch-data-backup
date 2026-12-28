#ifndef JB_H
#define JB_H

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif

#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <winioctl.h>

typedef unsigned long long u64;
typedef long long i64;

#define APP_TITLE   L"Jon Bunch Computer Repair"
#define APP_PRODUCT L"Portable Data Backup Utility"
#define APP_VER     L"1.1"
#define APP_URL     L"support.jonbunch.com"

#define PATHMAX 2048

/* items the user can select (bit mask) */
enum {
    IT_DOCS = 1, IT_PICS = 2, IT_DOWN = 4, IT_VIDS = 8,
    IT_DESK = 16, IT_MUSIC = 32, IT_BOOK = 64, IT_MAIL = 128
};

/* engine states */
enum { ST_IDLE = 0, ST_SCAN = 1, ST_COPY = 2, ST_DONE = 4, ST_CANCEL = 5, ST_ERROR = 6, ST_SCANDONE = 7 };

#define WM_ENG_DONE (WM_APP + 1)
#define WM_BL_RESULT (WM_APP + 3)

typedef struct { WCHAR *p; int len, cap; } SB;

typedef struct {
    int kind;                 /* 0 = nothing found, 1 = folder of user profiles, 2 = one profile folder */
    WCHAR usersDir[MAX_PATH]; /* folder that holds the profiles */
    WCHAR single[MAX_PATH];   /* kind 2: the profile folder itself */
    int n;
    WCHAR names[48][64];
} SrcInfo;

typedef struct {
    int restore;              /* 0 = backup, 1 = restore */
    int items;                /* IT_* mask (backup) */
    int allProfiles, skipJunk, skipCloud, verify, incremental;
    int scanOnly;             /* just measure, copy nothing */
    int srcMode;              /* 0 = this PC, 1 = another drive / offline Windows */
    int snapshot, checkBL;
    WCHAR srcPath[MAX_PATH];
    WCHAR destRoot[MAX_PATH]; /* backup: folder in which the dated folder is created */
    WCHAR customer[80];       /* text added to the backup folder name (ticket or name) */
    WCHAR cName[100], cPhone[60], cTicket[60], cDevice[160], cTech[80];
    WCHAR cNotes[1500];
    WCHAR restoreSrc[MAX_PATH];
    WCHAR restoreDst[MAX_PATH]; /* empty = original locations */
} EngParams;

typedef struct {
    int state, paused, verifying, restore;
    u64 scanFiles, scanBytes;
    u64 totFiles, totBytes;
    u64 doneFiles, copiedBytes, unitsDone, unitsTotal;
    u64 okFiles, skipFiles, failFiles;
    WCHAR cur[1024];
    WCHAR msg[300];
    WCHAR phase[120];
} EngSnap;

/* ---- util.c ---- */
void *MAlloc(size_t n);
void  MFree(void *p);
int   WLen(const WCHAR *s);
void  WCopy(WCHAR *d, const WCHAR *s, int cap);
void  WCat(WCHAR *d, const WCHAR *s, int cap);
void  WCatPath(WCHAR *d, const WCHAR *name, int cap);
int   WEqI(const WCHAR *a, const WCHAR *b);
int   WStartsI(const WCHAR *s, const WCHAR *prefix);
void  FmtU64(u64 v, WCHAR *out);
void  FmtComma(u64 v, WCHAR *out);
void  FmtSize(u64 bytes, WCHAR *out);
void  FmtHMS(u64 secs, WCHAR *out);
void  ErrText(DWORD code, WCHAR *out, int cap);
u64   MulDivU64(u64 a, u64 b, u64 c);
void  SBGrow(SB *s, int add);
void  SBA(SB *s, const WCHAR *t);
void  SBC(SB *s, WCHAR c);
void  SBE(SB *s, const WCHAR *t);
void  SBNum(SB *s, u64 v);
void  Crumb(const WCHAR *what);
void  DiagInit(void);
void  B64Enc(const BYTE *d, DWORD n, WCHAR *out);
void  FmtDur(u64 secs, WCHAR *out);

/* ---- engine.c ---- */
extern int   g_elevated;
extern WCHAR g_outDir[MAX_PATH];
extern WCHAR g_reportPath[MAX_PATH];
extern WCHAR g_logPath[MAX_PATH];
extern WCHAR g_compName[64], g_userName[64], g_osName[160];
extern HWND  g_notify;

void E_Init(void);
int  E_Start(const EngParams *p);
void E_Cancel(void);
void E_SetPause(int paused);
void E_Snapshot(EngSnap *s);
int  E_DrainLog(WCHAR *buf, int cap);
void E_FolderName(const WCHAR *customer, WCHAR *out, int cap);
int  E_GetFolder(int item, WCHAR *out);          /* current user's real location */
const WCHAR *E_ItemName(int item);
int  E_IsRunning(void);
void E_Wait(void);
int  E_DetectSource(const WCHAR *path, SrcInfo *si);

typedef struct { u64 files, bytes, needBytes, junk, cloud, errs, speed, freeBytes; int haveFree, nRows, nBig; } ScanSummary;
void E_ScanSummary(ScanSummary *s);
void E_ScanRow(int i, WCHAR *label, int cap, u64 *files, u64 *bytes);
void E_ScanBig(int i, WCHAR *label, int cap, u64 *files, u64 *bytes);

extern WCHAR g_appDir[MAX_PATH];

/* ---- snap.c ---- */
int    Snap_CheckBL(const WCHAR *drive, WCHAR *msg, int cap, volatile LONG *cancel);
WCHAR *Snap_Collect(int offline, const SrcInfo *si, const WCHAR *drive, volatile LONG *cancel, int *psOk);
void   Snap_Render(SB *html, const WCHAR *lines);
int    Snap_Alerts(SB *html, const WCHAR *lines, int offline);

#endif
