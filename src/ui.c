/* Jon Bunch Computer Repair - Portable Data Backup Utility : user interface */
#include "jb.h"
#include "logo_dims.h"

/* ------------------------------------------------------------------ colours */
#define C_BG      RGB(9, 22, 43)
#define C_HDR     RGB(11, 30, 64)
#define C_CARD    RGB(15, 36, 69)
#define C_CARDBD  RGB(30, 66, 118)
#define C_FIELD   RGB(7, 17, 35)
#define C_FIELDBD RGB(36, 78, 138)
#define C_TEXT    RGB(232, 241, 255)
#define C_MUTED   RGB(134, 160, 196)
#define C_ACCENT  RGB(30, 144, 255)
#define C_TEAL    RGB(25, 211, 197)
#define C_GREEN   RGB(46, 204, 113)
#define C_AMBER   RGB(240, 176, 48)
#define C_RED     RGB(236, 84, 84)

/* ------------------------------------------------------------------ ids */
enum {
    ID_SRC_PC = 101, ID_DEST, ID_BROWSE, ID_SRC_OFF, ID_SRCP, ID_SRCBROWSE,
    ID_IT0 = 110,                       /* 110..117 : 8 items (bit order) */
    ID_OP0 = 120,                       /* 120..128 : 9 options */
    ID_ADMIN = 129,
    ID_TAB_BACKUP = 130, ID_TAB_RESTORE, ID_TAB_CUST,
    ID_START = 140, ID_SCAN, ID_PAUSE, ID_CANCEL, ID_OPENF, ID_REPORT, ID_PRINT, ID_EJECT,
    ID_RLIST = 150, ID_RSRC, ID_RBROWSE, ID_RPROF, ID_RADIO_ORIG, ID_RADIO_CUST, ID_RDST, ID_RDBROWSE, ID_RINCR, ID_RVERIFY,
    ID_LOG = 170, ID_PROG = 171,
    ID_C_NAME = 180, ID_C_PHONE, ID_C_TICKET, ID_C_DEVICE, ID_C_TECH, ID_C_NOTES, ID_C_CLEAR,
    ID_SD_START = 300, ID_SD_CLOSE, ID_SD_LIST, ID_SD_BIG
};
#define NOPT 9

#define K_PRIMARY 1
#define K_SECOND  2
#define K_DANGER  3
#define K_CHECK   4
#define K_RADIO   5
#define K_TAB     6

#define CLIENT_W 920
#define CLIENT_H 694

/* ------------------------------------------------------------------ globals */
static HINSTANCE hInst;
static HWND hMain, hLogBox, hProg;
static int g_sc = 100;                      /* UI scale in percent */
static HFONT fNorm, fBold, fSmall, fTitle, fSub, fVal, fMuted, fFoot;
static int g_tab = 0;
static int g_haveResult = 0;
static int g_hoverId = 0;
static const BYTE *g_logoBits;
static WCHAR g_exeDir[MAX_PATH], g_exePath[MAX_PATH], g_iniPath[MAX_PATH];
static int g_installed;          /* running from Program Files (installed copy) instead of from a flash drive */

/* first removable drive (the technician's flash drive), else first fixed drive that is not the Windows drive */
static void DefaultDest(WCHAR *out)
{
    DWORD d = GetLogicalDrives(); WCHAR sysd[MAX_PATH]; int i, pass;
    GetWindowsDirectoryW(sysd, MAX_PATH);
    out[0] = 0;
    for (pass = 0; pass < 2 && !out[0]; pass++)
        for (i = 0; i < 26; i++) {
            WCHAR r[4]; UINT t;
            if (!(d & (1u << i))) continue;
            r[0] = (WCHAR)(L'A' + i); r[1] = L':'; r[2] = L'\\'; r[3] = 0;
            t = GetDriveTypeW(r);
            if (pass == 0 && t != DRIVE_REMOVABLE) continue;
            if (pass == 1 && (t != DRIVE_FIXED || (WCHAR)(r[0] | 32) == (WCHAR)(sysd[0] | 32))) continue;
            lstrcpyW(out, r); return;
        }
}

static void InitInstalledMode(void)
{
    WCHAR pf[MAX_PATH], pf2[MAX_PATH], ad[MAX_PATH]; int n;
    g_installed = 0;
    pf[0] = pf2[0] = 0;
    GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH);
    GetEnvironmentVariableW(L"ProgramFiles(x86)", pf2, MAX_PATH);
    if (pf[0]  && (n = WLen(pf))  > 0 && CompareStringW(LOCALE_INVARIANT, NORM_IGNORECASE, g_exeDir, n, pf, n)  == CSTR_EQUAL) g_installed = 1;
    if (pf2[0] && (n = WLen(pf2)) > 0 && CompareStringW(LOCALE_INVARIANT, NORM_IGNORECASE, g_exeDir, n, pf2, n) == CSTR_EQUAL) g_installed = 1;
    if (!g_installed) return;
    if (SHGetFolderPathW(NULL, CSIDL_APPDATA | CSIDL_FLAG_CREATE, NULL, 0, ad) == S_OK) {
        WCatPath(ad, L"Jon Bunch Computer Repair", MAX_PATH); CreateDirectoryW(ad, NULL);
        lstrcpyW(g_iniPath, ad); WCatPath(g_iniPath, L"JonBunch_Backup.ini", MAX_PATH);
    }
}

static WCHAR sFree[200], sNew[400], sStatus[500];
static COLORREF cFree, cStatus;
static WCHAR sStatL[4][40], sStatV[4][80];
static int g_permille, g_indet;
static WCHAR g_progStr[16];

static int g_wasRunning = 0;
static u64 elapsedMs, lastCopied, lastUnits, spdB, spdU;
static DWORD lastSample, lastTickMs;
static int g_destFat;
static int g_restoreProfMode;               /* 0 = backup itself holds the folders, 1 = list of profiles */
static WCHAR g_restoreBase[MAX_PATH];
static int g_endMsgShown;
static WCHAR g_lastOutDirShown[MAX_PATH];
static WCHAR sSrc[300], sBL[400];
static COLORREF cSrc, cBL;
static SrcInfo g_si;
static int g_blGen;
static LONG g_blNever;
static int g_sdDone, g_sdResult;

static int S(int v) { return MulDiv(v, g_sc, 100); }

static const WCHAR *kItemLbl[8] = { L"Documents", L"Pictures", L"Downloads", L"Videos", L"Desktop", L"Music", L"Browser bookmarks", L"Email data (Outlook, Thunderbird)" };
static const WCHAR *kOptLbl[NOPT] = {
    L"Back up ALL user profiles on this PC",
    L"Skip temp and system junk files",
    L"Skip cloud-only OneDrive files",
    L"Verify every copied file (CRC32 check)",
    L"Skip files already backed up (incremental)",
    L"Open the backup folder when finished",
    L"Play a sound when finished",
    L"Warn if the source drive is BitLocker-encrypted",
    L"Add a system snapshot to the report"
};

/* ------------------------------------------------------------------ small helpers */
static HWND Ctl(int id) { return GetDlgItem(hMain, id); }

static int  Chk(int id)  { return (int)(GetWindowLongPtrW(Ctl(id), GWLP_USERDATA) & 1); }
static void SetChk(int id, int v)
{
    HWND h = Ctl(id); LONG_PTR u = GetWindowLongPtrW(h, GWLP_USERDATA);
    u = (u & ~(LONG_PTR)1) | (v ? 1 : 0);
    SetWindowLongPtrW(h, GWLP_USERDATA, u);
    InvalidateRect(h, NULL, FALSE);
}

static HFONT MkFont(int px, int weight)
{
    return CreateFontW(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

static HWND MkBtnP(HWND par, int id, const WCHAR *text, int kind, int x, int y, int w, int h)
{
    HWND b = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                             S(x), S(y), S(w), S(h), par, (HMENU)(INT_PTR)id, hInst, NULL);
    SetWindowLongPtrW(b, GWLP_USERDATA, (LONG_PTR)(kind << 8));
    SendMessageW(b, WM_SETFONT, (WPARAM)fBold, TRUE);
    return b;
}
static HWND MkBtn(int id, const WCHAR *text, int kind, int x, int y, int w, int h)
{
    return MkBtnP(hMain, id, text, kind, x, y, w, h);
}

static HWND MkEdit(int id, int fx, int fy, int fw, int fh)
{
    TEXTMETRICW tm; HDC dc = GetDC(hMain); int eh; HWND e;
    SelectObject(dc, fNorm); GetTextMetricsW(dc, &tm); ReleaseDC(hMain, dc);
    eh = tm.tmHeight;
    e = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                        S(fx) + S(8), S(fy) + (S(fh) - eh) / 2, S(fw) - S(16), eh, hMain, (HMENU)(INT_PTR)id, hInst, NULL);
    SendMessageW(e, WM_SETFONT, (WPARAM)fNorm, TRUE);
    return e;
}

static HWND MkListP(HWND par, int id, int x, int y, int w, int h)
{
    HWND l = CreateWindowExW(0, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT,
                             S(x), S(y), S(w), S(h), par, (HMENU)(INT_PTR)id, hInst, NULL);
    SendMessageW(l, WM_SETFONT, (WPARAM)fNorm, TRUE);
    return l;
}
static HWND MkList(int id, int x, int y, int w, int h) { return MkListP(hMain, id, x, y, w, h); }

static void DarkScroll(HWND h)
{
    typedef HRESULT (WINAPI *PFN)(HWND, LPCWSTR, LPCWSTR);
    HMODULE m = LoadLibraryW(L"uxtheme.dll");
    if (m) {
        PFN f = (PFN)GetProcAddress(m, "SetWindowTheme");
        if (f) f(h, L"DarkMode_Explorer", NULL);
    }
}

static void Trim(WCHAR *s)
{
    int n = WLen(s), a = 0;
    while (n > 0 && (s[n - 1] == L' ' || s[n - 1] == L'\t' || s[n - 1] == L'"')) s[--n] = 0;
    while (s[a] == L' ' || s[a] == L'\t' || s[a] == L'"') a++;
    if (a) MoveMemory(s, s + a, (n - a + 1) * sizeof(WCHAR));
    n = WLen(s);
    if (n > 3 && (s[n - 1] == L'\\' || s[n - 1] == L'/')) s[n - 1] = 0;
}

static int IsRunningState(int st) { return st == ST_SCAN || st == ST_COPY; }

/* ------------------------------------------------------------------ settings (ini next to the exe) */
static void LoadSettings(void)
{
    int items = GetPrivateProfileIntW(L"Backup", L"Items", 15, g_iniPath);          /* docs,pics,down,vids */
    int opts  = GetPrivateProfileIntW(L"Backup", L"Opts11", -1, g_iniPath);
    WCHAR tech[80];
    int i;
    if (opts < 0) opts = GetPrivateProfileIntW(L"Backup", L"Options", 2 | 4 | 8 | 32 | 64, g_iniPath) | 128 | 256;   /* v1.0 file: new options on */
    for (i = 0; i < 8; i++) SetChk(ID_IT0 + i, (items >> i) & 1);
    for (i = 0; i < NOPT; i++) SetChk(ID_OP0 + i, (opts >> i) & 1);
    GetPrivateProfileStringW(L"Customer", L"Technician", L"", tech, 80, g_iniPath);
    SetWindowTextW(Ctl(ID_C_TECH), tech);
}

static void SaveSettings(void)
{
    int items = 0, opts = 0, i; WCHAR b[24], tech[80];
    for (i = 0; i < 8; i++) if (Chk(ID_IT0 + i)) items |= 1 << i;
    for (i = 0; i < NOPT; i++) if (Chk(ID_OP0 + i)) opts |= 1 << i;
    wsprintfW(b, L"%d", items); WritePrivateProfileStringW(L"Backup", L"Items", b, g_iniPath);
    wsprintfW(b, L"%d", opts);  WritePrivateProfileStringW(L"Backup", L"Opts11", b, g_iniPath);
    GetWindowTextW(Ctl(ID_C_TECH), tech, 80);
    WritePrivateProfileStringW(L"Customer", L"Technician", tech, g_iniPath);
}

/* ------------------------------------------------------------------ preview / disk info */
/* text added to the backup folder name: the ticket number, or the customer name if there is no ticket */
static void GetSuffix(WCHAR *out)
{
    WCHAR t[80];
    GetWindowTextW(Ctl(ID_C_TICKET), t, 80); Trim(t);
    if (!t[0]) { GetWindowTextW(Ctl(ID_C_NAME), t, 80); Trim(t); }
    lstrcpynW(out, t, 80);
}

static void UpdatePreview(void)
{
    WCHAR cust[80], dest[MAX_PATH], name[128], full[MAX_PATH + 140];
    ULARGE_INTEGER fa, tot, tf;
    GetSuffix(cust);
    GetWindowTextW(Ctl(ID_DEST), dest, MAX_PATH);
    Trim(dest);
    E_FolderName(cust, name, 128);
    lstrcpyW(sNew, L"New folder:  ");
    lstrcpyW(full, dest); WCatPath(full, name, MAX_PATH + 140);
    WCat(sNew, full, 400);

    g_destFat = 0;
    cFree = C_MUTED;
    if (dest[0] && GetDiskFreeSpaceExW(dest, &fa, &tot, &tf)) {
        WCHAR a[40], b[40], root[MAX_PATH], fs[32];
        FmtSize(fa.QuadPart, a); FmtSize(tot.QuadPart, b);
        wsprintfW(sFree, L"Free space: %s of %s", a, b);
        if (GetVolumePathNameW(dest, root, MAX_PATH) && GetVolumeInformationW(root, NULL, 0, NULL, NULL, NULL, fs, 32)) {
            WCat(sFree, L"   (", 200); WCat(sFree, fs, 200); WCat(sFree, L")", 200);
            if (WEqI(fs, L"FAT32") || WEqI(fs, L"FAT")) {
                g_destFat = 1; cFree = C_AMBER;
                WCat(sFree, L" - files over 4 GB can't be stored", 200);
            }
        }
    } else {
        lstrcpyW(sFree, dest[0] ? L"Folder not found - pick a destination" : L"Choose where to save the backup");
        cFree = C_AMBER;
    }
    InvalidateRect(hMain, NULL, FALSE);
}

/* ------------------------------------------------------------------ restore tab helpers */
static int HasStd(const WCHAR *dir)
{
    int i; WCHAR p[MAX_PATH];
    static const int k[6] = { IT_DOCS, IT_PICS, IT_DOWN, IT_VIDS, IT_DESK, IT_MUSIC };
    for (i = 0; i < 6; i++) {
        DWORD a;
        lstrcpyW(p, dir); WCatPath(p, E_ItemName(k[i]), MAX_PATH);
        a = GetFileAttributesW(p);
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) return 1;
    }
    return 0;
}

static void AddDirsTo(int listId, const WCHAR *dir, int digitsOnly)
{
    WCHAR pat[MAX_PATH], names[200][64]; int n = 0, i, j;
    WIN32_FIND_DATAW fd; HANDLE h;
    lstrcpyW(pat, dir); WCatPath(pat, L"*", MAX_PATH);
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (fd.cFileName[0] == L'.') continue;
            if (digitsOnly) {
                int ok = 1;
                for (i = 0; i < 8; i++) if (fd.cFileName[i] < L'0' || fd.cFileName[i] > L'9') ok = 0;
                if (!ok) continue;
            }
            if (n < 200) { lstrcpynW(names[n], fd.cFileName, 64); n++; }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    for (i = 1; i < n; i++) {                      /* insertion sort ascending */
        WCHAR t[64]; lstrcpyW(t, names[i]);
        for (j = i - 1; j >= 0 && lstrcmpiW(names[j], t) > 0; j--) lstrcpyW(names[j + 1], names[j]);
        lstrcpyW(names[j + 1], t);
    }
    for (i = n - 1; i >= 0; i--) SendDlgItemMessageW(hMain, listId, LB_ADDSTRING, 0, (LPARAM)names[i]);   /* newest first */
}

static void ScanBackupLayout(void)
{
    WCHAR p[MAX_PATH];
    GetWindowTextW(Ctl(ID_RSRC), p, MAX_PATH);
    Trim(p);
    SendDlgItemMessageW(hMain, ID_RPROF, LB_RESETCONTENT, 0, 0);
    lstrcpyW(g_restoreBase, p);
    g_restoreProfMode = 0;
    if (!p[0]) return;
    if (HasStd(p)) {
        SendDlgItemMessageW(hMain, ID_RPROF, LB_ADDSTRING, 0, (LPARAM)L"(this backup)");
        SendDlgItemMessageW(hMain, ID_RPROF, LB_SETCURSEL, 0, 0);
    } else {
        int n, i;
        g_restoreProfMode = 1;
        AddDirsTo(ID_RPROF, p, 0);
        n = (int)SendDlgItemMessageW(hMain, ID_RPROF, LB_GETCOUNT, 0, 0);
        for (i = 0; i < n; i++) {
            WCHAR nm[128], sub[MAX_PATH];
            SendDlgItemMessageW(hMain, ID_RPROF, LB_GETTEXT, i, (LPARAM)nm);
            lstrcpyW(sub, p); WCatPath(sub, nm, MAX_PATH);
            if (HasStd(sub)) { SendDlgItemMessageW(hMain, ID_RPROF, LB_SETCURSEL, i, 0); break; }
        }
    }
    InvalidateRect(hMain, NULL, FALSE);
}

static void FillBackupList(void)
{
    WCHAR dest[MAX_PATH];
    SendDlgItemMessageW(hMain, ID_RLIST, LB_RESETCONTENT, 0, 0);
    GetWindowTextW(Ctl(ID_DEST), dest, MAX_PATH);
    Trim(dest);
    if (dest[0]) AddDirsTo(ID_RLIST, dest, 1);
}

static void SelectBackupFromList(void)
{
    int sel = (int)SendDlgItemMessageW(hMain, ID_RLIST, LB_GETCURSEL, 0, 0);
    WCHAR nm[128], dest[MAX_PATH], full[MAX_PATH];
    if (sel < 0) return;
    SendDlgItemMessageW(hMain, ID_RLIST, LB_GETTEXT, sel, (LPARAM)nm);
    GetWindowTextW(Ctl(ID_DEST), dest, MAX_PATH); Trim(dest);
    lstrcpyW(full, dest); WCatPath(full, nm, MAX_PATH);
    SetWindowTextW(Ctl(ID_RSRC), full);
    ScanBackupLayout();
}

/* ------------------------------------------------------------------ source drive (offline Windows) */
static void GetSrcPath(WCHAR *out)
{
    GetWindowTextW(Ctl(ID_SRCP), out, MAX_PATH);
    Trim(out);
    if (out[0] && out[1] == L':' && !out[2]) { out[2] = L'\\'; out[3] = 0; }
}

typedef struct { HWND h; int gen; WCHAR drive[4]; } BLArg;
typedef struct { int gen, lvl; WCHAR msg[400]; } BLRes;

static DWORD WINAPI BLThread(LPVOID a)
{
    BLArg *x = (BLArg *)a; BLRes *r = (BLRes *)MAlloc(sizeof(BLRes));
    if (r) {
        r->gen = x->gen;
        r->lvl = Snap_CheckBL(x->drive, r->msg, 400, &g_blNever);
        PostMessageW(x->h, WM_BL_RESULT, 0, (LPARAM)r);
    }
    MFree(x);
    return 0;
}

static void StartBLCheck(const WCHAR *path)
{
    BLArg *a; HANDLE t;
    g_blGen++;
    sBL[0] = 0;
    if (!path[0] || path[1] != L':' || !Chk(ID_OP0 + 7)) { InvalidateRect(hMain, NULL, FALSE); return; }
    a = (BLArg *)MAlloc(sizeof(BLArg));
    if (!a) return;
    a->h = hMain; a->gen = g_blGen; a->drive[0] = path[0]; a->drive[1] = L':'; a->drive[2] = 0;
    wsprintfW(sBL, L"Checking whether drive %s is BitLocker-encrypted...", a->drive);
    cBL = C_MUTED;
    t = CreateThread(NULL, 0, BLThread, a, 0, NULL);
    if (t) CloseHandle(t); else { MFree(a); sBL[0] = 0; }
    InvalidateRect(hMain, NULL, FALSE);
}

static void UpdateSrcInfo(int checkBL)
{
    WCHAR p[MAX_PATH];
    int off = Chk(ID_SRC_OFF);
    if (!off) {
        wsprintfW(sSrc, L"Backing up the signed-in user (%s) on this computer.", g_userName);
        cSrc = C_MUTED; sBL[0] = 0; g_blGen++;
        InvalidateRect(hMain, NULL, FALSE);
        return;
    }
    GetSrcPath(p);
    if (!p[0]) {
        lstrcpyW(sSrc, L"Plug in the customer's drive, then pick it with Browse (for example D:\\).");
        cSrc = C_AMBER; sBL[0] = 0;
    } else if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) {
        lstrcpyW(sSrc, L"That drive or folder can't be found.");
        cSrc = C_AMBER; sBL[0] = 0;
    } else {
        E_DetectSource(p, &g_si);
        if (g_si.kind == 0) {
            lstrcpyW(sSrc, L"No Windows user folders found there. Pick the drive (D:\\), its Users folder, or one user folder.");
            cSrc = C_AMBER; sBL[0] = 0;
        } else {
            int i; WCHAR n[16];
            wsprintfW(n, L"%d", g_si.n);
            lstrcpyW(sSrc, g_si.kind == 2 ? L"One user profile: " : L"Windows user profiles found (");
            if (g_si.kind == 1) { WCat(sSrc, n, 300); WCat(sSrc, L"): ", 300); }
            for (i = 0; i < g_si.n && WLen(sSrc) < 240; i++) { if (i) WCat(sSrc, L", ", 300); WCat(sSrc, g_si.names[i], 300); }
            cSrc = C_GREEN;
            if (checkBL) StartBLCheck(p);
        }
    }
    InvalidateRect(hMain, NULL, FALSE);
}

/* ------------------------------------------------------------------ tabs */
static void SetTabFlag(int id, int on)
{
    LONG_PTR u = GetWindowLongPtrW(Ctl(id), GWLP_USERDATA);
    u = (u & ~(LONG_PTR)1) | (on ? 1 : 0);
    SetWindowLongPtrW(Ctl(id), GWLP_USERDATA, u);
}

static void ShowPage(int tab)
{
    int i, show;
    static const int bk[] = { ID_SRC_PC, ID_SRC_OFF, ID_SRCP, ID_SRCBROWSE, ID_DEST, ID_BROWSE,
                              ID_IT0, ID_IT0 + 1, ID_IT0 + 2, ID_IT0 + 3, ID_IT0 + 4, ID_IT0 + 5, ID_IT0 + 6, ID_IT0 + 7,
                              ID_OP0, ID_OP0 + 1, ID_OP0 + 2, ID_OP0 + 3, ID_OP0 + 4, ID_OP0 + 5, ID_OP0 + 6, ID_OP0 + 7, ID_OP0 + 8, ID_ADMIN };
    static const int rs[] = { ID_RLIST, ID_RSRC, ID_RBROWSE, ID_RPROF, ID_RADIO_ORIG, ID_RADIO_CUST, ID_RDST, ID_RDBROWSE, ID_RINCR, ID_RVERIFY };
    static const int cu[] = { ID_C_NAME, ID_C_PHONE, ID_C_TICKET, ID_C_DEVICE, ID_C_TECH, ID_C_NOTES, ID_C_CLEAR };
    g_tab = tab;
    show = (tab == 0) ? SW_SHOW : SW_HIDE;
    for (i = 0; i < (int)(sizeof(bk) / sizeof(bk[0])); i++) {
        HWND h = Ctl(bk[i]);
        if (!h) continue;
        if (bk[i] == ID_ADMIN && g_elevated) { ShowWindow(h, SW_HIDE); continue; }
        ShowWindow(h, show);
    }
    show = (tab == 1) ? SW_SHOW : SW_HIDE;
    for (i = 0; i < (int)(sizeof(rs) / sizeof(rs[0])); i++) ShowWindow(Ctl(rs[i]), show);
    show = (tab == 2) ? SW_SHOW : SW_HIDE;
    for (i = 0; i < (int)(sizeof(cu) / sizeof(cu[0])); i++) ShowWindow(Ctl(cu[i]), show);
    ShowWindow(Ctl(ID_SCAN), tab == 1 ? SW_HIDE : SW_SHOW);
    SetWindowTextW(Ctl(ID_START), tab == 1 ? L"START RESTORE" : L"START BACKUP");
    SetTabFlag(ID_TAB_BACKUP, tab == 0); SetTabFlag(ID_TAB_RESTORE, tab == 1); SetTabFlag(ID_TAB_CUST, tab == 2);
    if (tab == 1) { FillBackupList(); if (SendDlgItemMessageW(hMain, ID_RLIST, LB_GETCOUNT, 0, 0) > 0 && !GetWindowTextLengthW(Ctl(ID_RSRC))) { SendDlgItemMessageW(hMain, ID_RLIST, LB_SETCURSEL, 0, 0); SelectBackupFromList(); } }
    RedrawWindow(hMain, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

static void UpdateButtons(void)
{
    EngSnap s; int running, i, off;
    static const int inputs[] = { ID_SRC_PC, ID_SRC_OFF, ID_SRCP, ID_SRCBROWSE, ID_DEST, ID_BROWSE, ID_ADMIN, ID_RLIST, ID_RSRC, ID_RBROWSE, ID_RPROF, ID_RADIO_ORIG, ID_RADIO_CUST,
                                  ID_RDST, ID_RDBROWSE, ID_RINCR, ID_RVERIFY, ID_TAB_BACKUP, ID_TAB_RESTORE, ID_TAB_CUST,
                                  ID_C_NAME, ID_C_PHONE, ID_C_TICKET, ID_C_DEVICE, ID_C_TECH, ID_C_NOTES, ID_C_CLEAR };
    E_Snapshot(&s);
    running = IsRunningState(s.state);
    off = Chk(ID_SRC_OFF);
    for (i = 0; i < 8; i++) EnableWindow(Ctl(ID_IT0 + i), !running);
    for (i = 0; i < NOPT; i++) EnableWindow(Ctl(ID_OP0 + i), !running);
    EnableWindow(Ctl(ID_OP0), !running && !off);              /* an offline source always uses every profile found */
    for (i = 0; i < (int)(sizeof(inputs) / sizeof(inputs[0])); i++) EnableWindow(Ctl(inputs[i]), !running);
    EnableWindow(Ctl(ID_SRCP), !running && off);
    EnableWindow(Ctl(ID_SRCBROWSE), !running && off);
    EnableWindow(Ctl(ID_START), !running);
    EnableWindow(Ctl(ID_SCAN), !running);
    EnableWindow(Ctl(ID_PAUSE), running);
    EnableWindow(Ctl(ID_CANCEL), running);
    EnableWindow(Ctl(ID_OPENF), !running && g_haveResult);
    {   int rep = !running && g_haveResult && g_reportPath[0] && GetFileAttributesW(g_reportPath) != INVALID_FILE_ATTRIBUTES;
        EnableWindow(Ctl(ID_REPORT), rep);
        EnableWindow(Ctl(ID_PRINT), rep);
    }
    {
        WCHAR sys[8], dr[MAX_PATH]; int ok = 1;
        GetEnvironmentVariableW(L"SystemDrive", sys, 8);
        GetWindowTextW(Ctl(ID_DEST), dr, MAX_PATH);
        if (dr[0] && sys[0] && ((dr[0] | 32) == (sys[0] | 32))) ok = 0;
        EnableWindow(Ctl(ID_EJECT), !running && ok);
    }
    SetWindowTextW(Ctl(ID_PAUSE), s.paused ? L"Resume" : L"Pause");
    InvalidateRect(hMain, NULL, FALSE);
}

/* ------------------------------------------------------------------ folder picker */
static int CALLBACK BrowseCb(HWND h, UINT m, LPARAM l, LPARAM data)
{
    (void)l;
    if (m == BFFM_INITIALIZED && data) SendMessageW(h, BFFM_SETSELECTIONW, TRUE, data);
    return 0;
}

static int BrowseFolder(HWND owner, const WCHAR *title, WCHAR *inout)
{
    BROWSEINFOW bi; LPITEMIDLIST pidl; WCHAR disp[MAX_PATH]; int ok = 0;
    ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = owner; bi.pszDisplayName = disp; bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
    bi.lpfn = BrowseCb; bi.lParam = (LPARAM)inout;
    pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        if (SHGetPathFromIDListW(pidl, inout)) ok = 1;
        CoTaskMemFree(pidl);
    }
    return ok;
}

/* ------------------------------------------------------------------ start actions */
static void ResetStats(void)
{
    elapsedMs = 0; lastCopied = lastUnits = spdB = spdU = 0;
    lastSample = lastTickMs = GetTickCount();
    g_permille = 0; g_indet = 1; lstrcpyW(g_progStr, L"");
    lstrcpyW(sStatL[0], L"FILES"); lstrcpyW(sStatL[1], L"DATA"); lstrcpyW(sStatL[2], L"SPEED"); lstrcpyW(sStatL[3], L"TIME LEFT");
    lstrcpyW(sStatV[0], L"-"); lstrcpyW(sStatV[1], L"-"); lstrcpyW(sStatV[2], L"-"); lstrcpyW(sStatV[3], L"-");
    SetWindowTextW(hLogBox, L"");
    g_endMsgShown = 0;
}

static void BeginRun(const EngParams *p)
{
    ResetStats();
    g_notify = hMain;
    if (E_Start(p) != 0) {
        MessageBoxW(hMain, L"The operation could not be started.", APP_TITLE, MB_ICONERROR);
        return;
    }
    g_wasRunning = 1;
    g_haveResult = 0;
    g_reportPath[0] = 0;
    lstrcpyW(sStatus, p->restore ? L"Starting restore..." : (p->scanOnly ? L"Starting scan..." : L"Starting backup..."));
    cStatus = C_TEXT;
    UpdateButtons();
}

static void DoStartBackup(int scanOnly)
{
    EngParams p; int i, anySel = 0; WCHAR sys[8], src[MAX_PATH];
    ZeroMemory(&p, sizeof(p));
    GetWindowTextW(Ctl(ID_DEST), p.destRoot, MAX_PATH); Trim(p.destRoot);
    GetSuffix(p.customer);
    GetWindowTextW(Ctl(ID_C_NAME), p.cName, 100);     Trim(p.cName);
    GetWindowTextW(Ctl(ID_C_PHONE), p.cPhone, 60);    Trim(p.cPhone);
    GetWindowTextW(Ctl(ID_C_TICKET), p.cTicket, 60);  Trim(p.cTicket);
    GetWindowTextW(Ctl(ID_C_DEVICE), p.cDevice, 160); Trim(p.cDevice);
    GetWindowTextW(Ctl(ID_C_TECH), p.cTech, 80);      Trim(p.cTech);
    GetWindowTextW(Ctl(ID_C_NOTES), p.cNotes, 1500);
    for (i = 0; i < 8; i++) if (Chk(ID_IT0 + i)) { p.items |= 1 << i; anySel = 1; }
    p.allProfiles = Chk(ID_OP0); p.skipJunk = Chk(ID_OP0 + 1); p.skipCloud = Chk(ID_OP0 + 2);
    p.verify = Chk(ID_OP0 + 3); p.incremental = Chk(ID_OP0 + 4);
    p.checkBL = Chk(ID_OP0 + 7); p.snapshot = Chk(ID_OP0 + 8);
    p.scanOnly = scanOnly;
    p.srcMode = Chk(ID_SRC_OFF) ? 1 : 0;
    if (!anySel) { MessageBoxW(hMain, L"Please tick at least one thing to back up.", APP_TITLE, MB_ICONINFORMATION); return; }
    if (p.srcMode) {
        SrcInfo si;
        GetSrcPath(p.srcPath);
        if (!p.srcPath[0] || GetFileAttributesW(p.srcPath) == INVALID_FILE_ATTRIBUTES) {
            MessageBoxW(hMain, L"Choose the customer's drive first (use Browse next to \"Backup from\").", APP_TITLE, MB_ICONINFORMATION);
            return;
        }
        E_DetectSource(p.srcPath, &si);
        if (si.kind == 0) {
            MessageBoxW(hMain, L"No Windows user folders were found at the chosen location.\n\nPick the drive (for example D:\\), its Users folder, or one user's folder.", APP_TITLE, MB_ICONINFORMATION);
            return;
        }
        if ((si.kind == 1 && WStartsI(p.destRoot, si.usersDir)) || (si.kind == 2 && WStartsI(p.destRoot, si.single))) {
            MessageBoxW(hMain, L"The destination is inside the user folders being backed up.\nPlease pick the flash drive or another location.", APP_TITLE, MB_ICONWARNING);
            return;
        }
    }
    if (!p.destRoot[0] || !(GetFileAttributesW(p.destRoot) != INVALID_FILE_ATTRIBUTES)) {
        MessageBoxW(hMain, L"The destination folder doesn't exist.\nPlease choose where the backup should be saved (for example the flash drive).", APP_TITLE, MB_ICONINFORMATION);
        return;
    }
    /* never copy a folder into itself */
    for (i = 0; i < 6 && !p.srcMode; i++) {
        if (!(p.items & (1 << i))) continue;
        if (E_GetFolder(1 << i, src) && src[0] && WStartsI(p.destRoot, src)) {
            MessageBoxW(hMain, L"The destination is inside one of the folders being backed up.\nPlease pick the flash drive or another location.", APP_TITLE, MB_ICONWARNING);
            return;
        }
    }
    GetEnvironmentVariableW(L"SystemDrive", sys, 8);
    if (sys[0] && (p.destRoot[0] | 32) == (sys[0] | 32) && p.destRoot[1] == L':') {
        if (MessageBoxW(hMain, L"The destination is on the Windows (C:) drive, not on the flash drive.\n\nContinue anyway?", APP_TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    }
    if ((p.allProfiles || p.srcMode) && !g_elevated) {
        if (MessageBoxW(hMain, p.srcMode
            ? L"You are not running as administrator. Another drive's user folders (and its system settings, used for the snapshot) are usually off-limits to a standard user.\n\nTip: close this and use \"Restart as Administrator\".\n\nContinue with what is accessible?"
            : L"You are not running as administrator, so other users' folders may be unreadable.\n\nTip: close this and use \"Restart as Administrator\".\n\nContinue with what is accessible?",
            APP_TITLE, MB_YESNO | MB_ICONWARNING) != IDYES) return;
    }
    SaveSettings();
    BeginRun(&p);
}

static void DoStartRestore(void)
{
    EngParams p; int sel; WCHAR nm[128], msg[1200];
    ZeroMemory(&p, sizeof(p));
    p.restore = 1;
    ScanBackupLayout();
    lstrcpyW(p.restoreSrc, g_restoreBase);
    if (!p.restoreSrc[0]) { MessageBoxW(hMain, L"Choose a backup folder to restore from.", APP_TITLE, MB_ICONINFORMATION); return; }
    if (g_restoreProfMode) {
        sel = (int)SendDlgItemMessageW(hMain, ID_RPROF, LB_GETCURSEL, 0, 0);
        if (sel < 0) { MessageBoxW(hMain, L"This backup contains several profiles.\nSelect the profile to restore from the list.", APP_TITLE, MB_ICONINFORMATION); return; }
        SendDlgItemMessageW(hMain, ID_RPROF, LB_GETTEXT, sel, (LPARAM)nm);
        WCatPath(p.restoreSrc, nm, MAX_PATH);
    }
    if (!HasStd(p.restoreSrc)) { MessageBoxW(hMain, L"That folder doesn't contain Documents, Pictures, Downloads, Videos, Desktop or Music folders.", APP_TITLE, MB_ICONINFORMATION); return; }
    if (Chk(ID_RADIO_CUST)) {
        GetWindowTextW(Ctl(ID_RDST), p.restoreDst, MAX_PATH); Trim(p.restoreDst);
        if (!p.restoreDst[0]) { MessageBoxW(hMain, L"Choose the folder to restore into.", APP_TITLE, MB_ICONINFORMATION); return; }
        if (GetFileAttributesW(p.restoreDst) == INVALID_FILE_ATTRIBUTES) CreateDirectoryW(p.restoreDst, NULL);
    }
    p.incremental = Chk(ID_RINCR); p.verify = Chk(ID_RVERIFY);
    wsprintfW(msg, L"Restore files from:\n%s\n\nto:\n%s\n\nFiles with the same name may be overwritten. Continue?",
              p.restoreSrc, p.restoreDst[0] ? p.restoreDst : L"their original locations on this PC (current user)");
    if (MessageBoxW(hMain, msg, APP_TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    BeginRun(&p);
}

static DWORD WINAPI BeepThread(LPVOID a)
{
    (void)a;
    Beep(784, 110); Beep(988, 110); Beep(1319, 260);
    return 0;
}

static void DoEject(void)
{
    WCHAR drive[MAX_PATH], cmd[600], win[MAX_PATH];
    STARTUPINFOW si; PROCESS_INFORMATION pi;
    if (g_outDir[0] && g_haveResult) lstrcpyW(drive, g_outDir); else GetWindowTextW(Ctl(ID_DEST), drive, MAX_PATH);
    Trim(drive);
    if (!drive[0] || drive[1] != L':') { MessageBoxW(hMain, L"Can't work out which drive to eject.", APP_TITLE, MB_ICONINFORMATION); return; }
    GetSystemDirectoryW(win, MAX_PATH);
    wsprintfW(cmd, L"\"%s\\rundll32.exe\" shell32.dll,Control_RunDLL hotplug.dll", win);
    ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, DETACHED_PROCESS, NULL, win, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        DestroyWindow(hMain);
    } else {
        MessageBoxW(hMain, L"Couldn't open the eject dialog.\nUse \"Safely Remove Hardware\" in the taskbar instead.", APP_TITLE, MB_ICONWARNING);
    }
}

/* ------------------------------------------------------------------ periodic tick: status, speed, log */
static void AppendLog(const WCHAR *t)
{
    int len = GetWindowTextLengthW(hLogBox);
    if (len > 40000) {
        SendMessageW(hLogBox, EM_SETSEL, 0, 15000);
        SendMessageW(hLogBox, EM_REPLACESEL, FALSE, (LPARAM)L"");
        len = GetWindowTextLengthW(hLogBox);
    }
    SendMessageW(hLogBox, EM_SETSEL, len, len);
    SendMessageW(hLogBox, EM_REPLACESEL, FALSE, (LPARAM)t);
    SendMessageW(hLogBox, EM_SCROLLCARET, 0, 0);
}

static void Tick(void)
{
    static WCHAR lb[8192];
    EngSnap s; DWORD now = GetTickCount(); int running;
    WCHAR a[48], b[48], c[48];

    if (E_DrainLog(lb, 8192) > 0) AppendLog(lb);
    E_Snapshot(&s);
    running = IsRunningState(s.state);

    if (g_wasRunning || running) {
        if (running && !s.paused) elapsedMs += (u64)(now - lastTickMs);
        lastTickMs = now;
    }

    if (running) {
        if (s.state == ST_SCAN) {
            FmtComma(s.scanFiles, a); FmtSize(s.scanBytes, b);
            wsprintfW(sStatus, L"Scanning folders...  %s files found (%s)", a, b);
            lstrcpyW(sStatV[0], a); lstrcpyW(sStatV[1], b);
            lstrcpyW(sStatL[0], L"FILES FOUND"); lstrcpyW(sStatL[1], L"DATA FOUND");
            lstrcpyW(sStatV[2], L"-"); lstrcpyW(sStatV[3], L"-");
            g_indet = 1; lstrcpyW(g_progStr, L"Scanning...");
            if (s.phase[0]) { lstrcpyW(sStatus, s.phase); lstrcpyW(g_progStr, L"Working..."); }
            cStatus = C_TEXT;
        } else {
            u64 mult = (s.totBytes > 0 && s.unitsTotal >= s.totBytes * 2) ? 2 : 1;
            u64 dataDone = s.unitsDone / mult;
            lstrcpyW(sStatL[0], L"FILES"); lstrcpyW(sStatL[1], L"DATA"); lstrcpyW(sStatL[2], L"SPEED"); lstrcpyW(sStatL[3], L"TIME LEFT");
            g_indet = 0;
            g_permille = s.unitsTotal ? (int)MulDivU64(s.unitsDone, 1000, s.unitsTotal) : 0;
            if (g_permille > 1000) g_permille = 1000;
            wsprintfW(g_progStr, L"%d", g_permille / 10); lstrcatW(g_progStr, L"%");

            FmtComma(s.doneFiles, a); FmtComma(s.totFiles, b);
            wsprintfW(sStatV[0], L"%s / %s", a, b);
            FmtSize(dataDone, a); FmtSize(s.totBytes, b);
            wsprintfW(sStatV[1], L"%s / %s", a, b);

            if (now - lastSample >= 600 && !s.paused) {
                u64 dt = now - lastSample, dc = s.copiedBytes - lastCopied, du = s.unitsDone - lastUnits;
                u64 ib = MulDivU64(dc, 1000, dt), iu = MulDivU64(du, 1000, dt);
                spdB = spdB ? (spdB * 6 + ib * 4) / 10 : ib;
                spdU = spdU ? (spdU * 6 + iu * 4) / 10 : iu;
                lastSample = now; lastCopied = s.copiedBytes; lastUnits = s.unitsDone;
            } else if (s.paused) { lastSample = now; lastCopied = s.copiedBytes; lastUnits = s.unitsDone; }
            if (spdB > 0) { FmtSize(spdB, a); wsprintfW(sStatV[2], L"%s/s", a); } else lstrcpyW(sStatV[2], s.paused ? L"paused" : L"-");
            if (spdU > 0 && s.unitsTotal > s.unitsDone) {
                FmtHMS((s.unitsTotal - s.unitsDone) / spdU, c);
                lstrcpyW(sStatV[3], c);
            } else lstrcpyW(sStatV[3], spdU > 0 ? L"00:00:00" : L"calculating...");
            FmtHMS(elapsedMs / 1000, c);
            wsprintfW(sStatL[3], L"TIME LEFT  (elapsed %s)", c);

            if (s.paused) {
                lstrcpyW(sStatus, L"Paused - press Resume to continue");
                cStatus = C_AMBER;
            } else {
                lstrcpyW(sStatus, s.verifying ? L"Verifying: " : (s.restore ? L"Restoring: " : L"Copying: "));
                WCat(sStatus, s.cur, 500);
                cStatus = C_TEXT;
            }
        }
        InvalidateRect(hMain, NULL, FALSE);
        InvalidateRect(hProg, NULL, FALSE);
    }
}

static int ShowScanDialog(void);

static u64 EstSecs(u64 bytes, u64 files, u64 speed, int verify)
{
    u64 t;
    if (!speed) return 0;
    t = bytes / speed;
    if (verify) t += t / 2;            /* reading every file back adds roughly half again */
    t += files * 3 / 1000;             /* about 3 ms of overhead per file */
    return t ? t : 1;
}

static void OnDone(int st)
{
    EngSnap s; WCHAR a[48], b[48], c[48];
    E_Snapshot(&s);
    g_wasRunning = 0;
    g_haveResult = (st != ST_SCANDONE);
    g_indet = 0;
    {   static WCHAR lb[8192];
        while (E_DrainLog(lb, 8192) > 0) AppendLog(lb);
    }
    FmtComma(s.okFiles, a);
    FmtSize(s.totBytes, b);
    FmtHMS(elapsedMs / 1000, c);
    lstrcpyW(sStatL[0], L"FILES"); lstrcpyW(sStatL[1], L"DATA"); lstrcpyW(sStatL[2], L"SPEED"); lstrcpyW(sStatL[3], L"ELAPSED");
    FmtComma(s.doneFiles, a); FmtComma(s.totFiles, b);
    wsprintfW(sStatV[0], L"%s / %s", a, b);
    lstrcpyW(sStatV[3], c);
    lstrcpyW(sStatV[2], L"-");
    if (st == ST_DONE) {
        WCHAR f[48], d[48];
        FmtComma(s.okFiles, f); FmtSize(s.totBytes, d);
        g_permille = 1000; lstrcpyW(g_progStr, L"100%");
        FmtSize(s.totBytes, b); FmtSize(s.totBytes, a); wsprintfW(sStatV[1], L"%s / %s", a, b);
        if (s.failFiles > 0) {
            wsprintfW(sStatus, L"Finished with %u problem file(s). %s files copied - see the report for details.", (unsigned)s.failFiles, f);
            cStatus = C_AMBER;
        } else {
            wsprintfW(sStatus, s.restore ? L"Restore complete - %s files restored." : L"Backup complete - %s files saved to %s", f, g_outDir);
            cStatus = C_GREEN;
        }
    } else if (st == ST_SCANDONE) {
        ScanSummary ss; WCHAR f[48], d[48], sp[48], tm[48];
        E_ScanSummary(&ss);
        FmtComma(ss.files, f); FmtSize(ss.bytes, d);
        lstrcpyW(sStatL[0], L"FILES FOUND"); lstrcpyW(sStatL[1], L"DATA FOUND");
        lstrcpyW(sStatL[2], L"DRIVE WRITE SPEED"); lstrcpyW(sStatL[3], L"ESTIMATED TIME");
        lstrcpyW(sStatV[0], f); lstrcpyW(sStatV[1], d);
        if (ss.speed) { FmtSize(ss.speed, sp); lstrcatW(sp, L"/s"); FmtDur(EstSecs(ss.bytes, ss.files, ss.speed, Chk(ID_OP0 + 3)), tm); }
        else { lstrcpyW(sp, L"unknown"); lstrcpyW(tm, L"unknown"); }
        lstrcpyW(sStatV[2], sp); lstrcpyW(sStatV[3], tm);
        lstrcpyW(sStatus, L"Scan complete - nothing was copied. Review the results, then start the backup if all looks right.");
        cStatus = C_GREEN;
        g_permille = 0; g_progStr[0] = 0;
    } else if (st == ST_CANCEL) {
        lstrcpyW(sStatus, L"Cancelled. Anything already copied was left in place.");
        cStatus = C_AMBER;
        wsprintfW(g_progStr, L"%d", g_permille / 10); lstrcatW(g_progStr, L"%");
    } else {
        lstrcpyW(sStatus, L"Stopped - see the message and the log below.");
        cStatus = C_RED;
        g_permille = 0; g_progStr[0] = 0;
        UpdateButtons();
        RedrawWindow(hMain, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        if (s.msg[0]) MessageBoxW(hMain, s.msg, APP_TITLE, MB_ICONERROR);
    }
    UpdateButtons();
    InvalidateRect(hMain, NULL, TRUE);
    InvalidateRect(hProg, NULL, FALSE);
    if (st == ST_SCANDONE) {
        RedrawWindow(hMain, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        if (ShowScanDialog()) DoStartBackup(0);
        return;
    }
    if (st == ST_DONE || st == ST_CANCEL) {
        if (st == ST_DONE && Chk(ID_OP0 + 6)) { HANDLE h = CreateThread(NULL, 0, BeepThread, NULL, 0, NULL); if (h) CloseHandle(h); }
        if (st == ST_DONE && Chk(ID_OP0 + 5) && g_outDir[0]) ShellExecuteW(hMain, L"open", s.restore ? L"" : g_outDir, NULL, NULL, SW_SHOWNORMAL);
        {   FLASHWINFO fi; ZeroMemory(&fi, sizeof(fi)); fi.cbSize = sizeof(fi); fi.hwnd = hMain; fi.dwFlags = FLASHW_ALL | FLASHW_TIMERNOFG; fi.uCount = 3; FlashWindowEx(&fi); }
    }
}

/* ------------------------------------------------------------------ painting */
static void Txt(HDC dc, const WCHAR *s, int x, int y, int w, int h, HFONT f, COLORREF c, UINT fl)
{
    RECT r; r.left = S(x); r.top = S(y); r.right = S(x + w); r.bottom = S(y + h);
    SelectObject(dc, f); SetTextColor(dc, c); SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, s, -1, &r, fl | DT_NOPREFIX);
}

static void RR(HDC dc, int l, int t, int r, int b, int rad, COLORREF fill, COLORREF border)
{
    HPEN pen = CreatePen(PS_SOLID, 1, border); HBRUSH br = CreateSolidBrush(fill);
    HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, br);
    RoundRect(dc, l, t, r, b, rad * 2, rad * 2);
    SelectObject(dc, op); SelectObject(dc, ob);
    DeleteObject(pen); DeleteObject(br);
}

static void Card(HDC dc, int x, int y, int w, int h) { RR(dc, S(x), S(y), S(x + w), S(y + h), S(8), C_CARD, C_CARDBD); }
static void Field(HDC dc, int x, int y, int w, int h) { RR(dc, S(x), S(y), S(x + w), S(y + h), S(6), C_FIELD, C_FIELDBD); }

static void GradH(HDC dc, int l, int t, int r, int b, COLORREF c1, COLORREF c2)
{
    TRIVERTEX v[2]; GRADIENT_RECT gr = { 0, 1 };
    v[0].x = l; v[0].y = t; v[0].Red = (COLOR16)(GetRValue(c1) << 8); v[0].Green = (COLOR16)(GetGValue(c1) << 8); v[0].Blue = (COLOR16)(GetBValue(c1) << 8); v[0].Alpha = 0;
    v[1].x = r; v[1].y = b; v[1].Red = (COLOR16)(GetRValue(c2) << 8); v[1].Green = (COLOR16)(GetGValue(c2) << 8); v[1].Blue = (COLOR16)(GetBValue(c2) << 8); v[1].Alpha = 0;
    GradientFill(dc, v, 2, &gr, 1, GRADIENT_FILL_RECT_H);
}

static void DrawLogo(HDC dc, int x, int y, int h)
{
    BITMAPINFO bi; int w = h * LOGO_W / LOGO_H;
    if (!g_logoBits) return;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = LOGO_W; bi.bmiHeader.biHeight = -LOGO_H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 24; bi.bmiHeader.biCompression = BI_RGB;
    SetStretchBltMode(dc, HALFTONE); SetBrushOrgEx(dc, 0, 0, NULL);
    StretchDIBits(dc, x, y, w, h, 0, 0, LOGO_W, LOGO_H, g_logoBits, &bi, DIB_RGB_COLORS, SRCCOPY);
}

static void PaintMain(HDC dc)
{
    WCHAR t[300]; int i;
    RECT rc = { 0, 0, S(CLIENT_W), S(CLIENT_H) };
    HBRUSH bg = CreateSolidBrush(C_BG);
    FillRect(dc, &rc, bg); DeleteObject(bg);

    /* header */
    { HBRUSH hb = CreateSolidBrush(C_HDR); RECT r = { 0, 0, S(CLIENT_W), S(100) }; FillRect(dc, &r, hb); DeleteObject(hb); }
    GradH(dc, 0, S(100), S(CLIENT_W), S(103), C_ACCENT, C_TEAL);
    DrawLogo(dc, S(14), S(5), S(90));
    Txt(dc, L"JON BUNCH COMPUTER REPAIR", 296, 12, 610, 38, fTitle, C_TEXT, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
    Txt(dc, L"PORTABLE DATA BACKUP UTILITY", 298, 50, 500, 18, fSub, C_TEAL, DT_LEFT | DT_SINGLELINE);
    wsprintfW(t, L"%s   |   User: %s   |   %s", g_compName, g_userName, g_osName);
    Txt(dc, t, 298, 72, 610, 18, fMuted, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    Txt(dc, L"v" APP_VER, 800, 54, 106, 16, fMuted, C_MUTED, DT_RIGHT | DT_SINGLELINE);

    /* page cards */
    Card(dc, 16, 146, 452, 342);
    Card(dc, 480, 146, 424, 342);

    if (g_tab == 0) {
        Txt(dc, L"BACKUP FROM", 30, 154, 400, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Field(dc, 30, 222, 326, 28);
        Txt(dc, sSrc, 30, 254, 424, 16, fMuted, cSrc, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        Txt(dc, L"SAVE BACKUP TO", 30, 276, 400, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Field(dc, 30, 292, 326, 28);
        Txt(dc, sFree, 30, 324, 420, 16, fMuted, cFree, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        Txt(dc, sNew, 30, 341, 420, 16, fMuted, C_TEXT, DT_LEFT | DT_SINGLELINE | DT_PATH_ELLIPSIS);
        Txt(dc, L"WHAT TO BACK UP", 30, 364, 400, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Txt(dc, L"OPTIONS", 494, 154, 400, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        if (sBL[0]) Txt(dc, sBL, 494, 400, 396, 32, fMuted, cBL, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);
        /* admin status */
        if (g_elevated) {
            HBRUSH gb = CreateSolidBrush(C_GREEN); HGDIOBJ ob = SelectObject(dc, gb); HPEN np = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
            Ellipse(dc, S(496), S(442), S(506), S(452));
            SelectObject(dc, ob); SelectObject(dc, np); DeleteObject(gb);
            Txt(dc, L"Running as administrator - all user folders can be read", 514, 437, 380, 20, fMuted, C_GREEN, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        } else {
            Txt(dc, L"Standard user - other drives' user folders may need administrator:", 494, 436, 400, 16, fMuted, C_MUTED, DT_LEFT | DT_SINGLELINE);
        }
    } else if (g_tab == 1) {
        Txt(dc, L"BACKUPS FOUND ON THE DESTINATION DRIVE", 30, 154, 420, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Field(dc, 30, 170, 420, 118);
        Field(dc, 30, 296, 326, 28);
        Txt(dc, L"PROFILE IN THIS BACKUP", 30, 336, 420, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Field(dc, 30, 354, 420, 124);
        Txt(dc, L"RESTORE TO", 494, 154, 400, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Field(dc, 494, 228, 296, 28);
        Txt(dc, L"OPTIONS", 494, 268, 400, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Txt(dc, L"Restores Documents, Pictures, Downloads, Videos, Desktop and Music. Bookmarks and email folders stay in the backup so you can import them by hand.",
            494, 354, 396, 66, fMuted, C_MUTED, DT_LEFT | DT_WORDBREAK);
    } else {
        Txt(dc, L"CUSTOMER NAME", 30, 154, 420, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Field(dc, 30, 170, 420, 28);
        Txt(dc, L"PHONE", 30, 204, 420, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Field(dc, 30, 220, 420, 28);
        Txt(dc, L"TICKET / WORK ORDER NUMBER", 30, 254, 420, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Field(dc, 30, 270, 420, 28);
        Txt(dc, L"DEVICE  (make, model, serial number)", 30, 304, 420, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Field(dc, 30, 320, 420, 28);
        Txt(dc, L"TECHNICIAN", 30, 354, 420, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Field(dc, 30, 370, 420, 28);
        Txt(dc, L"The ticket number (or the customer name if there is no ticket) is added to the backup folder name.", 30, 408, 420, 32, fMuted, C_MUTED, DT_LEFT | DT_WORDBREAK);
        Txt(dc, L"TECHNICIAN NOTES  (printed on the report)", 494, 154, 400, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Field(dc, 494, 170, 396, 232);
        Txt(dc, L"Everything on this tab is printed on the report, above a signature line for the customer and one for you. Customer details are stored only in that report and log; the program remembers just the technician name.",
            494, 412, 396, 66, fMuted, C_MUTED, DT_LEFT | DT_WORDBREAK);
    }

    /* progress card */
    Card(dc, 16, 494, 888, 126);
    Txt(dc, sStatus, 30, 500, 860, 20, fBold, cStatus, DT_LEFT | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_VCENTER);
    for (i = 0; i < 4; i++) {
        int x = 30 + i * 216;
        Txt(dc, sStatL[i], x, 547, 212, 14, fSmall, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        Txt(dc, sStatV[i], x, 560, 212, 22, fVal, C_TEXT, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    /* footer */
    Txt(dc, L"Jon Bunch Computer Repair  \x2022  Rochester, NY", 16, 671, 300, 18, fMuted, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
    Txt(dc, APP_URL, 310, 669, 300, 22, fFoot, C_TEAL, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    Txt(dc, L"Portable  \x2022  runs from the USB drive", 604, 671, 300, 18, fMuted, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
}

/* owner-drawn buttons / checkboxes / tabs */
static void DrawBtn(const DRAWITEMSTRUCT *di)
{
    HDC dc = di->hDC; RECT r = di->rcItem; HWND h = di->hwndItem;
    LONG_PTR ud = GetWindowLongPtrW(h, GWLP_USERDATA);
    int kind = (int)((ud >> 8) & 0xFF), checked = (int)(ud & 1), hover = (g_hoverId == (int)di->CtlID);
    int dis = (di->itemState & ODS_DISABLED) != 0, press = (di->itemState & ODS_SELECTED) != 0;
    WCHAR txt[120]; COLORREF fill, border, tc; HBRUSH bg;
    int w = r.right - r.left, ht = r.bottom - r.top;

    GetWindowTextW(h, txt, 120);
    bg = CreateSolidBrush(kind == K_TAB ? C_BG : C_CARD);
    FillRect(dc, &r, bg); DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);

    if (kind == K_CHECK || kind == K_RADIO) {
        int bs = S(18), by = r.top + (ht - bs) / 2;
        COLORREF bc = dis ? RGB(50, 70, 100) : (hover ? C_TEAL : C_FIELDBD);
        if (kind == K_CHECK) {
            RR(dc, r.left + 1, by, r.left + 1 + bs, by + bs, S(4), checked ? (dis ? RGB(40, 80, 130) : C_ACCENT) : C_FIELD, checked ? (dis ? RGB(40, 80, 130) : C_ACCENT) : bc);
            if (checked) {
                HPEN pen = CreatePen(PS_SOLID, S(2), dis ? RGB(150, 170, 200) : RGB(255, 255, 255)); HGDIOBJ op = SelectObject(dc, pen);
                MoveToEx(dc, r.left + 1 + S(4), by + S(9), NULL); LineTo(dc, r.left + 1 + S(8), by + S(13)); LineTo(dc, r.left + 1 + S(14), by + S(5));
                SelectObject(dc, op); DeleteObject(pen);
            }
        } else {
            HBRUSH fb = CreateSolidBrush(C_FIELD); HPEN pen = CreatePen(PS_SOLID, 1, bc);
            HGDIOBJ ob = SelectObject(dc, fb), op = SelectObject(dc, pen);
            Ellipse(dc, r.left + 1, by, r.left + 1 + bs, by + bs);
            SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(fb); DeleteObject(pen);
            if (checked) {
                HBRUSH ab = CreateSolidBrush(dis ? RGB(40, 80, 130) : C_ACCENT); HPEN np = (HPEN)GetStockObject(NULL_PEN);
                ob = SelectObject(dc, ab); op = SelectObject(dc, np);
                Ellipse(dc, r.left + 1 + S(5), by + S(5), r.left + 1 + S(14), by + S(14));
                SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(ab);
            }
        }
        {   RECT tr = r; tr.left += bs + S(10);
            SelectObject(dc, fNorm); SetTextColor(dc, dis ? RGB(90, 112, 145) : C_TEXT);
            DrawTextW(dc, txt, -1, &tr, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
        if (di->itemState & ODS_FOCUS) {
            RECT fr = r; fr.left += bs + S(6); InflateRect(&fr, 0, -S(1));
            HPEN pen = CreatePen(PS_DOT, 1, C_MUTED); HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
            Rectangle(dc, fr.left, fr.top, fr.right, fr.bottom);
            SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(pen);
        }
        return;
    }

    if (kind == K_TAB) {
        if (checked) {
            RR(dc, r.left, r.top, r.right, r.bottom + S(10), S(8), C_CARD, C_CARDBD);
            { HBRUSH ab = CreateSolidBrush(C_ACCENT); RECT ar = { r.left + S(10), r.top, r.right - S(10), r.top + S(3) }; FillRect(dc, &ar, ab); DeleteObject(ab); }
            tc = C_TEXT;
        } else {
            RR(dc, r.left, r.top + S(4), r.right, r.bottom + S(10), S(8), hover ? RGB(20, 44, 82) : RGB(12, 29, 56), RGB(24, 52, 94));
            tc = hover ? C_TEXT : C_MUTED;
        }
        if (dis && !checked) tc = RGB(80, 100, 130);
        SelectObject(dc, fBold); SetTextColor(dc, tc);
        { RECT tr = r; if (!checked) tr.top += S(4); DrawTextW(dc, txt, -1, &tr, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX); }
        return;
    }

    /* push buttons */
    if (dis) { fill = RGB(20, 40, 70); border = RGB(34, 58, 96); tc = RGB(90, 112, 145); }
    else if (kind == K_PRIMARY) { fill = press ? RGB(20, 110, 205) : (hover ? RGB(70, 170, 255) : C_ACCENT); border = RGB(90, 180, 255); tc = RGB(255, 255, 255); }
    else if (kind == K_DANGER)  { fill = press ? RGB(120, 30, 40) : (hover ? RGB(170, 52, 64) : RGB(140, 40, 52)); border = RGB(200, 80, 90); tc = RGB(255, 235, 235); }
    else                        { fill = press ? RGB(18, 42, 80) : (hover ? RGB(34, 74, 134) : RGB(24, 54, 100)); border = hover ? C_ACCENT : RGB(48, 96, 164); tc = C_TEXT; }
    RR(dc, r.left, r.top, r.right, r.bottom, S(6), fill, border);
    SelectObject(dc, fBold); SetTextColor(dc, tc);
    { RECT tr = r; if (press && !dis) OffsetRect(&tr, 0, 1); DrawTextW(dc, txt, -1, &tr, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX); }
    (void)w;
}

static void DrawList(const DRAWITEMSTRUCT *di)
{
    HDC dc = di->hDC; RECT r = di->rcItem; WCHAR t[300]; HBRUSH b;
    if ((int)di->itemID < 0) return;
    b = CreateSolidBrush((di->itemState & ODS_SELECTED) ? RGB(28, 96, 180) : C_FIELD);
    FillRect(dc, &r, b); DeleteObject(b);
    t[0] = 0;
    SendMessageW(di->hwndItem, LB_GETTEXT, di->itemID, (LPARAM)t);
    SelectObject(dc, fNorm); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, C_TEXT);
    r.left += S(8);
    DrawTextW(dc, t, -1, &r, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
}

/* ------------------------------------------------------------------ progress bar control */
static LRESULT CALLBACK ProgProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT rc; HDC md; HBITMAP bmp, ob; int W, H;
        GetClientRect(h, &rc); W = rc.right; H = rc.bottom;
        md = CreateCompatibleDC(dc); bmp = CreateCompatibleBitmap(dc, W, H); ob = (HBITMAP)SelectObject(md, bmp);
        {   HBRUSH bg = CreateSolidBrush(C_CARD); FillRect(md, &rc, bg); DeleteObject(bg); }
        RR(md, 0, 0, W, H, H / 2, RGB(5, 13, 28), C_FIELDBD);
        {
            HRGN rg = CreateRoundRectRgn(2, 2, W - 1, H - 1, H - 2, H - 2);
            int fl = 2, fr;
            SelectClipRgn(md, rg);
            if (g_indet) {
                int bw = W / 4, span = W + bw, pos = (int)((GetTickCount() / 6) % (DWORD)span) - bw;
                fl = pos; fr = pos + bw;
                if (fl < 2) fl = 2;
                if (fr > W - 2) fr = W - 2;
                if (fr > fl) GradH(md, fl, 2, fr, H - 2, C_ACCENT, C_TEAL);
            } else {
                fr = 2 + MulDiv(W - 4, g_permille, 1000);
                if (fr > 4) GradH(md, 2, 2, fr, H - 2, C_ACCENT, C_TEAL);
            }
            SelectClipRgn(md, NULL); DeleteObject(rg);
        }
        if (g_progStr[0]) {
            RECT tr = rc; SetBkMode(md, TRANSPARENT); SelectObject(md, fBold);
            SetTextColor(md, RGB(0, 0, 0)); OffsetRect(&tr, 1, 1); DrawTextW(md, g_progStr, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            tr = rc; SetTextColor(md, RGB(255, 255, 255)); DrawTextW(md, g_progStr, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        BitBlt(dc, 0, 0, W, H, md, 0, 0, SRCCOPY);
        SelectObject(md, ob); DeleteObject(bmp); DeleteDC(md);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

/* ------------------------------------------------------------------ hover highlight */
static void HoverTick(HWND h)
{
    POINT pt; HWND under; int nid = 0;
    GetCursorPos(&pt); under = WindowFromPoint(pt);
    if (under && GetParent(under) == h) {
        LONG_PTR ud = GetWindowLongPtrW(under, GWLP_USERDATA);
        int k = (int)((ud >> 8) & 0xFF);
        if (k >= K_PRIMARY && k <= K_TAB) nid = GetDlgCtrlID(under);
    }
    if (nid != g_hoverId) {
        HWND a = g_hoverId ? GetDlgItem(h, g_hoverId) : NULL, b = nid ? GetDlgItem(h, nid) : NULL;
        g_hoverId = nid;
        if (a) InvalidateRect(a, NULL, FALSE);
        if (b) InvalidateRect(b, NULL, FALSE);
    }
}

/* ------------------------------------------------------------------ scan results dialog */
static WCHAR sdLine[5][260]; static COLORREF sdCol[5]; static int sdLines;

static void DrawScanRow(const DRAWITEMSTRUCT *di)
{
    HDC dc = di->hDC; RECT r = di->rcItem; WCHAR t[420], *c[4]; int n = 0, k, big = (di->CtlID == ID_SD_BIG); HBRUSH b; WCHAR *q;
    if ((int)di->itemID < 0) return;
    b = CreateSolidBrush((di->itemID & 1) ? RGB(10, 25, 50) : C_FIELD);
    FillRect(dc, &r, b); DeleteObject(b);
    t[0] = 0; SendMessageW(di->hwndItem, LB_GETTEXT, di->itemID, (LPARAM)t);
    c[0] = t; c[1] = c[2] = c[3] = t + WLen(t);
    for (q = t; *q && n < 3; q++) if (*q == L'\t') { *q = 0; c[++n] = q + 1; }
    SelectObject(dc, fNorm); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, C_TEXT);
    {   RECT tr = r; tr.left = r.left + S(8); tr.right = r.left + S(big ? 250 : 172);
        DrawTextW(dc, c[0], -1, &tr, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS); }
    if (big) {
        RECT tr = r; tr.left = r.left + S(254); tr.right = r.left + S(316);
        DrawTextW(dc, c[1], -1, &tr, DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    } else {
        static const int rx[3] = { 255, 335, 412 }, wd[3] = { 80, 76, 70 };
        for (k = 0; k < 3; k++) {
            RECT tr = r; tr.left = r.left + S(rx[k] - wd[k]); tr.right = r.left + S(rx[k]);
            SetTextColor(dc, k == 2 ? C_MUTED : C_TEXT);
            DrawTextW(dc, c[k + 1], -1, &tr, DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        }
    }
}

static LRESULT CALLBACK ScanProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT rc; HDC md; HBITMAP bmp, ob; int i;
        GetClientRect(h, &rc);
        md = CreateCompatibleDC(dc); bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom); ob = (HBITMAP)SelectObject(md, bmp);
        { HBRUSH b = CreateSolidBrush(C_BG); FillRect(md, &rc, b); DeleteObject(b); }
        { HBRUSH b = CreateSolidBrush(C_HDR); RECT r = { 0, 0, rc.right, S(46) }; FillRect(md, &r, b); DeleteObject(b); }
        GradH(md, 0, S(46), rc.right, S(49), C_ACCENT, C_TEAL);
        Txt(md, L"SCAN RESULTS  -  nothing has been copied", 16, 10, 700, 28, fSub, C_TEXT, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        Card(md, 16, 60, 788, 112);
        for (i = 0; i < sdLines; i++) Txt(md, sdLine[i], 30, 68 + i * 20, 760, 18, i == 0 ? fBold : fNorm, sdCol[i], DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        Txt(md, L"BY FOLDER", 16, 182, 200, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Txt(md, L"FILES", 16 + 255 - 80, 182, 80, 14, fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE);
        Txt(md, L"SIZE", 16 + 335 - 76, 182, 76, 14, fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE);
        Txt(md, L"EST. TIME", 16 + 412 - 70, 182, 70, 14, fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE);
        Txt(md, L"LARGEST SUBFOLDERS", 464, 182, 200, 14, fSmall, C_TEAL, DT_LEFT | DT_SINGLELINE);
        Txt(md, L"Times are estimates: a short write test on the destination drive, about half again more when verifying, plus about 3 ms per file. Lots of small files make a backup slower than the estimate.",
            16, 472, 788, 36, fMuted, C_MUTED, DT_LEFT | DT_WORDBREAK);
        Card(md, 16, 514, 788, 44);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, md, 0, 0, SRCCOPY);
        SelectObject(md, ob); DeleteObject(bmp); DeleteDC(md);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CTLCOLORLISTBOX: {
        static HBRUSH hb;
        if (!hb) hb = CreateSolidBrush(C_FIELD);
        SetTextColor((HDC)w, C_TEXT); SetBkColor((HDC)w, C_FIELD);
        return (LRESULT)hb;
    }
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)l;
        if (mi->CtlType == ODT_LISTBOX) { mi->itemHeight = S(22); return TRUE; }
        break;
    }
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *di = (const DRAWITEMSTRUCT *)l;
        if (di->CtlType == ODT_BUTTON) DrawBtn(di); else if (di->CtlType == ODT_LISTBOX) DrawScanRow(di);
        return TRUE;
    }
    case WM_TIMER: HoverTick(h); return 0;
    case WM_COMMAND:
        if (LOWORD(w) == ID_SD_START) { g_sdResult = 1; g_sdDone = 1; return 0; }
        if (LOWORD(w) == ID_SD_CLOSE || LOWORD(w) == IDCANCEL) { g_sdResult = 0; g_sdDone = 1; return 0; }
        return 0;
    case WM_CLOSE: g_sdResult = 0; g_sdDone = 1; return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

/* shows what the scan found; returns 1 if the user chose to start the backup now */
static int ShowScanDialog(void)
{
    ScanSummary ss; WCHAR a[48], b[48], c[64], lab[300], row[520]; u64 fl, by; int i, enough = 1, verify = Chk(ID_OP0 + 3);
    int W = 820, H = 566, saveHover = g_hoverId; HWND dlg, lb1, lb2, bs; MSG msg; RECT wr, mr; DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    E_ScanSummary(&ss);

    sdLines = 0;
    FmtComma(ss.files, a); FmtSize(ss.bytes, b);
    wsprintfW(sdLine[0], L"Total to back up:   %s files,  %s", a, b); sdCol[0] = C_TEXT;
    if (ss.speed) {
        FmtDur(EstSecs(ss.bytes, ss.files, ss.speed, verify), c); FmtSize(ss.speed, a);
        wsprintfW(sdLine[1], L"Estimated time:   about %s   (the destination drive wrote about %s/s)", c, a);
    } else lstrcpyW(sdLine[1], L"Estimated time:   can't be estimated (the destination drive could not be speed-tested)");
    sdCol[1] = C_TEXT;
    if (ss.haveFree) {
        enough = ss.needBytes + (8ULL << 20) <= ss.freeBytes;
        FmtSize(ss.freeBytes, a); FmtSize(ss.needBytes, b);
        if (enough) wsprintfW(sdLine[2], L"Space on destination:   %s free - enough", a);
        else wsprintfW(sdLine[2], L"Space on destination:   NOT ENOUGH - needs %s, only %s free", b, a);
        sdCol[2] = enough ? C_GREEN : C_RED;
    } else { lstrcpyW(sdLine[2], L"Space on destination:   unknown"); sdCol[2] = C_MUTED; }
    sdLines = 3;
    if (ss.junk || ss.cloud) {
        FmtComma(ss.junk, a); FmtComma(ss.cloud, b);
        wsprintfW(sdLine[sdLines], L"Not included:   %s temp/system junk files,  %s cloud-only files", a, b); sdCol[sdLines++] = C_MUTED;
    }
    if (ss.errs) {
        FmtComma(ss.errs, a);
        wsprintfW(sdLine[sdLines], L"%s folder(s) could not be read (permissions) - they are missing from these numbers.", a); sdCol[sdLines++] = C_AMBER;
    }

    wr.left = 0; wr.top = 0; wr.right = S(W); wr.bottom = S(H);
    AdjustWindowRect(&wr, style, FALSE);
    GetWindowRect(hMain, &mr);
    dlg = CreateWindowExW(0, L"JBScan", L"Scan results - Jon Bunch Computer Repair", style,
                          mr.left + ((mr.right - mr.left) - (wr.right - wr.left)) / 2, mr.top + ((mr.bottom - mr.top) - (wr.bottom - wr.top)) / 2,
                          wr.right - wr.left, wr.bottom - wr.top, hMain, NULL, hInst, NULL);
    if (!dlg) return 0;
    lb1 = MkListP(dlg, ID_SD_LIST, 16, 200, 436, 266);
    lb2 = MkListP(dlg, ID_SD_BIG, 464, 200, 340, 266);
    DarkScroll(lb1); DarkScroll(lb2);
    for (i = 0; i < ss.nRows; i++) {
        WCHAR f1[40], f2[40], f3[40];
        E_ScanRow(i, lab, 200, &fl, &by);
        FmtComma(fl, f1); FmtSize(by, f2);
        if (ss.speed && (fl || by)) FmtDur(EstSecs(by, fl, ss.speed, verify), f3); else lstrcpyW(f3, L"-");
        wsprintfW(row, L"%s\t%s\t%s\t%s", lab, f1, f2, f3);
        SendMessageW(lb1, LB_ADDSTRING, 0, (LPARAM)row);
    }
    for (i = 0; i < ss.nBig; i++) {
        WCHAR f2[40];
        E_ScanBig(i, lab, 200, &fl, &by);
        FmtSize(by, f2);
        wsprintfW(row, L"%s\t%s", lab, f2);
        SendMessageW(lb2, LB_ADDSTRING, 0, (LPARAM)row);
    }
    if (ss.nBig == 0) SendMessageW(lb2, LB_ADDSTRING, 0, (LPARAM)L"(nothing large found)");
    bs = MkBtnP(dlg, ID_SD_START, L"START BACKUP NOW", K_PRIMARY, 26, 521, 200, 30);
    MkBtnP(dlg, ID_SD_CLOSE, L"Close", K_SECOND, 232, 521, 100, 30);
    if (!enough) EnableWindow(bs, FALSE);
    SetTimer(dlg, 1, 80, NULL);

    g_sdDone = 0; g_sdResult = 0; g_hoverId = 0;
    EnableWindow(hMain, FALSE);
    ShowWindow(dlg, SW_SHOW);
    SetForegroundWindow(dlg);
    while (!g_sdDone) {
        int r = (int)GetMessageW(&msg, NULL, 0, 0);
        if (r <= 0) { if (r == 0) PostQuitMessage((int)msg.wParam); break; }
        if (!IsDialogMessageW(dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    EnableWindow(hMain, TRUE);
    KillTimer(dlg, 1);
    DestroyWindow(dlg);
    g_hoverId = saveHover;
    SetForegroundWindow(hMain);
    return g_sdResult;
}

/* ------------------------------------------------------------------ main window */
static void CreateControls(void)
{
    int i, col, row;
    MkBtn(ID_TAB_BACKUP, L"BACKUP", K_TAB, 16, 112, 150, 34);
    MkBtn(ID_TAB_RESTORE, L"RESTORE", K_TAB, 172, 112, 150, 34);
    MkBtn(ID_TAB_CUST, L"CUSTOMER", K_TAB, 328, 112, 150, 34);

    /* ---- backup page ---- */
    MkBtn(ID_SRC_PC, L"This computer (the signed-in user)", K_RADIO, 30, 172, 420, 22);
    MkBtn(ID_SRC_OFF, L"Another drive - a PC that won't start, plugged in", K_RADIO, 30, 196, 420, 22);
    MkEdit(ID_SRCP, 30, 222, 326, 28);
    MkBtn(ID_SRCBROWSE, L"Browse...", K_SECOND, 362, 222, 88, 28);
    MkEdit(ID_DEST, 30, 292, 326, 28);
    MkBtn(ID_BROWSE, L"Browse...", K_SECOND, 362, 292, 88, 28);
    for (i = 0; i < 8; i++) {
        col = i / 4; row = i % 4;
        MkBtn(ID_IT0 + i, kItemLbl[i], K_CHECK, 30 + col * 196, 382 + row * 24, col ? 232 : 190, 22);
    }
    for (i = 0; i < NOPT; i++) MkBtn(ID_OP0 + i, kOptLbl[i], K_CHECK, 494, 174 + i * 25, 396, 22);
    MkBtn(ID_ADMIN, L"Restart as Administrator", K_SECOND, 494, 454, 196, 28);

    /* ---- restore page ---- */
    MkList(ID_RLIST, 31, 171, 418, 116);
    MkEdit(ID_RSRC, 30, 296, 326, 28);
    MkBtn(ID_RBROWSE, L"Browse...", K_SECOND, 362, 296, 88, 28);
    MkList(ID_RPROF, 31, 355, 418, 122);
    MkBtn(ID_RADIO_ORIG, L"Original locations on this PC (current user)", K_RADIO, 494, 176, 396, 22);
    MkBtn(ID_RADIO_CUST, L"A folder I choose:", K_RADIO, 494, 202, 396, 22);
    MkEdit(ID_RDST, 494, 228, 296, 28);
    MkBtn(ID_RDBROWSE, L"Browse...", K_SECOND, 796, 228, 94, 28);
    MkBtn(ID_RINCR, L"Skip files that are already identical", K_CHECK, 494, 292, 396, 22);
    MkBtn(ID_RVERIFY, L"Verify every restored file (CRC32 check)", K_CHECK, 494, 318, 396, 22);

    /* ---- customer page ---- */
    MkEdit(ID_C_NAME, 30, 170, 420, 28);
    MkEdit(ID_C_PHONE, 30, 220, 420, 28);
    MkEdit(ID_C_TICKET, 30, 270, 420, 28);
    MkEdit(ID_C_DEVICE, 30, 320, 420, 28);
    MkEdit(ID_C_TECH, 30, 370, 420, 28);
    {
        HWND n = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
                                 S(494) + S(8), S(170) + S(6), S(396) - S(16), S(232) - S(12), hMain, (HMENU)(INT_PTR)ID_C_NOTES, hInst, NULL);
        SendMessageW(n, WM_SETFONT, (WPARAM)fNorm, TRUE);
        SendMessageW(n, EM_SETLIMITTEXT, 1400, 0);
        DarkScroll(n);
    }
    MkBtn(ID_C_CLEAR, L"Clear customer info", K_SECOND, 30, 448, 170, 28);

    /* ---- progress / actions ---- */
    hProg = CreateWindowExW(0, L"JBProgress", L"", WS_CHILD | WS_VISIBLE, S(30), S(522), S(860), S(22), hMain, (HMENU)(INT_PTR)ID_PROG, hInst, NULL);
    MkBtn(ID_START, L"START BACKUP", K_PRIMARY, 30, 586, 150, 28);
    MkBtn(ID_SCAN, L"Scan Only", K_SECOND, 186, 586, 100, 28);
    MkBtn(ID_PAUSE, L"Pause", K_SECOND, 292, 586, 76, 28);
    MkBtn(ID_CANCEL, L"Cancel", K_DANGER, 374, 586, 76, 28);
    MkBtn(ID_OPENF, L"Open Folder", K_SECOND, 466, 586, 104, 28);
    MkBtn(ID_REPORT, L"View Report", K_SECOND, 576, 586, 100, 28);
    MkBtn(ID_PRINT, L"Print", K_SECOND, 682, 586, 70, 28);
    MkBtn(ID_EJECT, L"Eject & Exit", K_SECOND, 758, 586, 132, 28);

    hLogBox = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                              S(16), S(626), S(888), S(38), hMain, (HMENU)(INT_PTR)ID_LOG, hInst, NULL);
    SendMessageW(hLogBox, WM_SETFONT, (WPARAM)fMuted, TRUE);
    SendMessageW(hLogBox, EM_SETLIMITTEXT, 200000, 0);
    DarkScroll(hLogBox); DarkScroll(Ctl(ID_RLIST)); DarkScroll(Ctl(ID_RPROF));

    SetChk(ID_SRC_PC, 1); SetChk(ID_SRC_OFF, 0);
    SetChk(ID_RADIO_ORIG, 1); SetChk(ID_RADIO_CUST, 0);
    SetChk(ID_RINCR, 1); SetChk(ID_RVERIFY, 1);
    if (g_installed) { WCHAR dd[MAX_PATH]; DefaultDest(dd); SetWindowTextW(Ctl(ID_DEST), dd); }
    else SetWindowTextW(Ctl(ID_DEST), g_exeDir);
    SendMessageW(Ctl(ID_C_NAME), EM_SETLIMITTEXT, 90, 0);
    SendMessageW(Ctl(ID_C_PHONE), EM_SETLIMITTEXT, 50, 0);
    SendMessageW(Ctl(ID_C_TICKET), EM_SETLIMITTEXT, 50, 0);
    SendMessageW(Ctl(ID_C_DEVICE), EM_SETLIMITTEXT, 150, 0);
    SendMessageW(Ctl(ID_C_TECH), EM_SETLIMITTEXT, 70, 0);
    SendMessageW(Ctl(ID_SRCP), EM_SETCUEBANNER, FALSE, (LPARAM)L"e.g. D:\\   (the customer's drive)");
    SendMessageW(Ctl(ID_C_TICKET), EM_SETCUEBANNER, FALSE, (LPARAM)L"e.g. T-1234");
    LoadSettings();
}

static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_CREATE:
        hMain = h;
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT rc; HDC md; HBITMAP bmp, ob;
        GetClientRect(h, &rc);
        md = CreateCompatibleDC(dc); bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom); ob = (HBITMAP)SelectObject(md, bmp);
        PaintMain(md);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, md, 0, 0, SRCCOPY);
        SelectObject(md, ob); DeleteObject(bmp); DeleteDC(md);
        EndPaint(h, &ps);
        return 0;
    }

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORLISTBOX: {
        HDC dc = (HDC)w; static HBRUSH hb;
        if (!hb) hb = CreateSolidBrush(C_FIELD);
        SetTextColor(dc, C_TEXT);
        SetBkColor(dc, C_FIELD);
        if ((HWND)l == hLogBox) SetTextColor(dc, C_MUTED);
        return (LRESULT)hb;
    }

    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)l;
        if (mi->CtlType == ODT_LISTBOX) { mi->itemHeight = S(22); return TRUE; }
        break;
    }

    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *di = (const DRAWITEMSTRUCT *)l;
        if (di->CtlType == ODT_BUTTON) DrawBtn(di);
        else if (di->CtlType == ODT_LISTBOX) DrawList(di);
        return TRUE;
    }

    case WM_COMMAND: {
        int id = LOWORD(w), code = HIWORD(w);
        if ((id == ID_C_NAME || id == ID_C_TICKET || id == ID_DEST) && code == EN_CHANGE) { UpdatePreview(); if (id == ID_DEST && g_tab == 1) FillBackupList(); UpdateButtons(); return 0; }
        if (id == ID_SRCP && code == EN_CHANGE) { UpdateSrcInfo(0); SetTimer(hMain, 3, 900, NULL); return 0; }   /* BitLocker check once typing pauses */
        if (id == ID_SRCP && code == EN_KILLFOCUS) { UpdateSrcInfo(1); return 0; }
        if (id == ID_RSRC && code == EN_KILLFOCUS) { ScanBackupLayout(); return 0; }
        if (id == ID_RLIST && code == LBN_SELCHANGE) { SelectBackupFromList(); return 0; }
        if (code != BN_CLICKED && code != 0 && id != ID_RLIST) return 0;
        if (id >= ID_IT0 && id <= ID_IT0 + 7) { SetChk(id, !Chk(id)); return 0; }
        if (id >= ID_OP0 && id <= ID_OP0 + NOPT - 1) {
            SetChk(id, !Chk(id));
            if (id == ID_OP0 + 7 && Chk(ID_SRC_OFF)) UpdateSrcInfo(1);
            return 0;
        }
        switch (id) {
        case ID_RINCR: case ID_RVERIFY: SetChk(id, !Chk(id)); break;
        case ID_RADIO_ORIG: SetChk(ID_RADIO_ORIG, 1); SetChk(ID_RADIO_CUST, 0); break;
        case ID_RADIO_CUST: SetChk(ID_RADIO_ORIG, 0); SetChk(ID_RADIO_CUST, 1); break;
        case ID_TAB_BACKUP: ShowPage(0); break;
        case ID_TAB_RESTORE: ShowPage(1); break;
        case ID_TAB_CUST: ShowPage(2); break;
        case ID_SRC_PC: SetChk(ID_SRC_PC, 1); SetChk(ID_SRC_OFF, 0); UpdateSrcInfo(0); UpdateButtons(); break;
        case ID_SRC_OFF: SetChk(ID_SRC_PC, 0); SetChk(ID_SRC_OFF, 1); UpdateSrcInfo(1); UpdateButtons(); break;
        case ID_SRCBROWSE: {
            WCHAR p[MAX_PATH]; GetSrcPath(p);
            if (BrowseFolder(h, L"Choose the customer's drive (for example D:\\), or its Users folder:", p)) { SetWindowTextW(Ctl(ID_SRCP), p); UpdateSrcInfo(1); }
            break;
        }
        case ID_C_CLEAR: {
            static const int f[] = { ID_C_NAME, ID_C_PHONE, ID_C_TICKET, ID_C_DEVICE, ID_C_NOTES };
            int i;
            for (i = 0; i < 5; i++) SetWindowTextW(Ctl(f[i]), L"");
            UpdatePreview();
            break;
        }
        case ID_SCAN: DoStartBackup(1); break;
        case ID_BROWSE: {
            WCHAR p[MAX_PATH]; GetWindowTextW(Ctl(ID_DEST), p, MAX_PATH);
            if (BrowseFolder(h, L"Choose where to save the backup (for example your flash drive):", p)) SetWindowTextW(Ctl(ID_DEST), p);
            break;
        }
        case ID_RBROWSE: {
            WCHAR p[MAX_PATH]; GetWindowTextW(Ctl(ID_RSRC), p, MAX_PATH);
            if (!p[0]) GetWindowTextW(Ctl(ID_DEST), p, MAX_PATH);
            if (BrowseFolder(h, L"Select the backup folder to restore from:", p)) { SetWindowTextW(Ctl(ID_RSRC), p); ScanBackupLayout(); }
            break;
        }
        case ID_RDBROWSE: {
            WCHAR p[MAX_PATH]; GetWindowTextW(Ctl(ID_RDST), p, MAX_PATH);
            if (BrowseFolder(h, L"Select the folder to restore into:", p)) { SetWindowTextW(Ctl(ID_RDST), p); SetChk(ID_RADIO_ORIG, 0); SetChk(ID_RADIO_CUST, 1); }
            break;
        }
        case ID_START: if (g_tab == 1) DoStartRestore(); else DoStartBackup(0); break;
        case ID_PAUSE: {
            EngSnap s; E_Snapshot(&s);
            E_SetPause(!s.paused);
            lastSample = GetTickCount();
            UpdateButtons();
            break;
        }
        case ID_CANCEL:
            if (MessageBoxW(h, L"Stop now? Files already copied will be kept.", APP_TITLE, MB_YESNO | MB_ICONQUESTION) == IDYES) E_Cancel();
            break;
        case ID_OPENF: {
            EngSnap s; E_Snapshot(&s);
            if (s.restore) {
                WCHAR d[MAX_PATH]; GetWindowTextW(Ctl(ID_RDST), d, MAX_PATH);
                if (Chk(ID_RADIO_CUST) && d[0]) ShellExecuteW(h, L"open", d, NULL, NULL, SW_SHOWNORMAL);
                else { WCHAR f[MAX_PATH]; if (E_GetFolder(IT_DOCS, f)) ShellExecuteW(h, L"open", f, NULL, NULL, SW_SHOWNORMAL); }
            } else if (g_outDir[0]) ShellExecuteW(h, L"open", g_outDir, NULL, NULL, SW_SHOWNORMAL);
            break;
        }
        case ID_REPORT:
            if (g_reportPath[0]) ShellExecuteW(h, L"open", g_reportPath, NULL, NULL, SW_SHOWNORMAL);
            break;
        case ID_PRINT:
            if (g_reportPath[0]) {
                HINSTANCE r = ShellExecuteW(h, L"print", g_reportPath, NULL, NULL, SW_SHOWNORMAL);
                if ((INT_PTR)r <= 32) {
                    ShellExecuteW(h, L"open", g_reportPath, NULL, NULL, SW_SHOWNORMAL);
                    MessageBoxW(h, L"The report opened in your browser - press Ctrl+P there to print it.", APP_TITLE, MB_ICONINFORMATION);
                }
            }
            break;
        case ID_EJECT: DoEject(); break;
        case ID_ADMIN: {
            HINSTANCE r = ShellExecuteW(h, L"runas", g_exePath, NULL, g_exeDir, SW_SHOWNORMAL);
            if ((INT_PTR)r > 32) DestroyWindow(h);
            break;
        }
        }
        return 0;
    }

    case WM_TIMER:
        if (w == 1) {
            HoverTick(h);
            Tick();
        } else if (w == 3) {
            KillTimer(h, 3);
            if (Chk(ID_SRC_OFF) && !g_wasRunning) UpdateSrcInfo(1);
        } else if (w == 2) {
            if (!IsRunningState((int)0) && !g_wasRunning) { UpdatePreview(); }
        }
        return 0;

    case WM_ENG_DONE:
        OnDone((int)w);
        return 0;

    case WM_BL_RESULT: {
        BLRes *r = (BLRes *)l;
        if (r) {
            if (r->gen == g_blGen && Chk(ID_SRC_OFF)) {
                lstrcpynW(sBL, r->msg, 400);
                if (r->lvl == 2) {          /* short version for the small status area; the full text is in the error box and log */
                    WCHAR d[4]; d[0] = r->msg[6]; d[1] = L':'; d[2] = 0;
                    wsprintfW(sBL, L"Drive %s is BitLocker-LOCKED - unlock it in File Explorer first (right-click the drive > Unlock Drive), then try again.", d);
                }
                cBL = r->lvl == 2 ? C_RED : (r->lvl == 1 ? C_AMBER : (r->lvl == 0 ? C_GREEN : C_MUTED));
                InvalidateRect(h, NULL, FALSE);
            }
            MFree(r);
        }
        return 0;
    }

    case WM_CLOSE:
        if (E_IsRunning()) {
            if (MessageBoxW(h, L"A job is still running. Stop it and exit?", APP_TITLE, MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
            E_Cancel(); E_Wait();
        }
        DestroyWindow(h);
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

/* ------------------------------------------------------------------ splash */
static DWORD g_splashT0;
static LRESULT CALLBACK SplashProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT rc; HDC md; HBITMAP bmp, ob; int W, H; DWORD el = GetTickCount() - g_splashT0;
        GetClientRect(h, &rc); W = rc.right; H = rc.bottom;
        md = CreateCompatibleDC(dc); bmp = CreateCompatibleBitmap(dc, W, H); ob = (HBITMAP)SelectObject(md, bmp);
        { HBRUSH b = CreateSolidBrush(C_HDR); FillRect(md, &rc, b); DeleteObject(b); }
        {   HPEN pen = CreatePen(PS_SOLID, 2, C_ACCENT); HGDIOBJ op = SelectObject(md, pen), ob2 = SelectObject(md, GetStockObject(NULL_BRUSH));
            Rectangle(md, 1, 1, W, H); SelectObject(md, op); SelectObject(md, ob2); DeleteObject(pen); }
        { int lh = S(170); DrawLogo(md, (W - lh * LOGO_W / LOGO_H) / 2, S(16), lh); }
        Txt(md, L"Portable Data Backup Utility", 0, 196, 560, 22, fSub, C_TEAL, DT_CENTER | DT_SINGLELINE);
        {   int bw = S(300), bx = (W - bw) / 2, by = S(232), fill = (int)((el * (DWORD)bw) / 1500); if (fill > bw) fill = bw;
            RR(md, bx, by, bx + bw, by + S(8), S(4), RGB(5, 13, 28), C_FIELDBD);
            if (fill > S(8)) { HRGN rg = CreateRoundRectRgn(bx, by, bx + fill, by + S(8), S(8), S(8)); SelectClipRgn(md, rg); GradH(md, bx, by, bx + bw, by + S(8), C_ACCENT, C_TEAL); SelectClipRgn(md, NULL); DeleteObject(rg); }
        }
        BitBlt(dc, 0, 0, W, H, md, 0, 0, SRCCOPY);
        SelectObject(md, ob); DeleteObject(bmp); DeleteDC(md);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void ShowSplash(void)
{
    typedef BOOL (WINAPI *PFN_SLWA)(HWND, COLORREF, BYTE, DWORD);
    HWND sp; int W = S(560), H = S(262), sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    PFN_SLWA slwa = (PFN_SLWA)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetLayeredWindowAttributes");
    MSG msg; DWORD t0, el;
    sp = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | (slwa ? 0x80000 /*WS_EX_LAYERED*/ : 0), L"JBSplash", L"", WS_POPUP,
                         (sw - W) / 2, (sh - H) / 2, W, H, NULL, NULL, hInst, NULL);
    if (!sp) return;
    if (slwa) slwa(sp, 0, 0, 2 /*LWA_ALPHA*/);
    ShowWindow(sp, SW_SHOWNOACTIVATE);
    g_splashT0 = t0 = GetTickCount();
    for (;;) {
        BYTE a;
        el = GetTickCount() - t0;
        if (el > 1700) break;
        a = el < 300 ? (BYTE)(el * 255 / 300) : (el > 1450 ? (BYTE)((1700 - el) * 255 / 250) : 255);
        if (slwa) slwa(sp, 0, a, 2);
        InvalidateRect(sp, NULL, FALSE);
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        Sleep(15);
    }
    DestroyWindow(sp);
}

/* ------------------------------------------------------------------ entry */
static void LoadLogo(void)
{
    HRSRC r = FindResourceW(NULL, L"LOGOBIN", (LPCWSTR)RT_RCDATA);
    if (r) {
        HGLOBAL g = LoadResource(NULL, r);
        if (g && SizeofResource(NULL, r) >= (DWORD)(LOGO_W * LOGO_H * 3)) g_logoBits = (const BYTE *)LockResource(g);
    }
}

static void CalcScale(void)
{
    HDC sdc = GetDC(NULL); int dpi = GetDeviceCaps(sdc, LOGPIXELSX); RECT wa; int availH, availW, capH, frame;
    ReleaseDC(NULL, sdc);
    g_sc = MulDiv(dpi, 100, 96);
    if (g_sc < 100) g_sc = 100;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    capH = GetSystemMetrics(SM_CYCAPTION); frame = GetSystemMetrics(SM_CYFIXEDFRAME) * 2;
    availH = (wa.bottom - wa.top) - capH - frame - 8;
    availW = (wa.right - wa.left) - GetSystemMetrics(SM_CXFIXEDFRAME) * 2 - 8;
    if (MulDiv(CLIENT_H, g_sc, 100) > availH) g_sc = MulDiv(availH, 100, CLIENT_H);
    if (MulDiv(CLIENT_W, g_sc, 100) > availW) g_sc = MulDiv(availW, 100, CLIENT_W);
    if (g_sc < 60) g_sc = 60;
}

static int AppMain(void)
{
    WNDCLASSW wc; MSG msg; RECT wr; DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    int sw, sh, W, H, i;
    WCHAR win[MAX_PATH];

    hInst = GetModuleHandleW(NULL);
    DiagInit();
    GetWindowsDirectoryW(win, MAX_PATH);
    SetCurrentDirectoryW(win);                       /* never keep the flash drive busy */
    OleInitialize(NULL);
    {   typedef BOOL (WINAPI *PFN)(void);
        PFN f = (PFN)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDPIAware");
        if (f) f();
    }
    GetModuleFileNameW(NULL, g_exePath, MAX_PATH);
    lstrcpyW(g_exeDir, g_exePath);
    for (i = WLen(g_exeDir) - 1; i > 0; i--) if (g_exeDir[i] == L'\\') { g_exeDir[i] = 0; break; }
    if (WLen(g_exeDir) == 2) WCat(g_exeDir, L"\\", MAX_PATH);       /* "E:" -> "E:\" */
    lstrcpyW(g_appDir, g_exeDir);
    lstrcpyW(g_iniPath, g_exeDir); WCatPath(g_iniPath, L"JonBunch_Backup.ini", MAX_PATH);
    Crumb(L"paths ok");
    InitInstalledMode();
    Crumb(L"install mode checked");

    E_Init();
    Crumb(L"engine init ok");
    CalcScale();
    LoadLogo();
    Crumb(L"logo loaded");

    fNorm = MkFont(13, FW_NORMAL); fBold = MkFont(13, FW_SEMIBOLD); fSmall = MkFont(11, FW_BOLD);
    fTitle = MkFont(28, FW_SEMIBOLD); fSub = MkFont(14, FW_SEMIBOLD); fVal = MkFont(16, FW_SEMIBOLD);
    fMuted = MkFont(12, FW_NORMAL); fFoot = MkFont(15, FW_BOLD);

    ZeroMemory(&wc, sizeof(wc));
    wc.hInstance = hInst; wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"JBSplash"; wc.lpfnWndProc = SplashProc; RegisterClassW(&wc);
    wc.lpszClassName = L"JBProgress"; wc.lpfnWndProc = ProgProc; RegisterClassW(&wc);
    wc.lpszClassName = L"JBScan"; wc.lpfnWndProc = ScanProc; RegisterClassW(&wc);
    wc.lpszClassName = L"JBMain"; wc.lpfnWndProc = MainProc;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hbrBackground = NULL;
    RegisterClassW(&wc);

    Crumb(L"classes registered");
    ShowSplash();
    Crumb(L"splash shown");

    wr.left = 0; wr.top = 0; wr.right = S(CLIENT_W); wr.bottom = S(CLIENT_H);
    AdjustWindowRect(&wr, style, FALSE);
    W = wr.right - wr.left; H = wr.bottom - wr.top;
    {   RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0); sw = wa.right - wa.left; sh = wa.bottom - wa.top;
        hMain = CreateWindowExW(0, L"JBMain", APP_TITLE L"  -  Data Backup", style,
                                wa.left + (sw - W) / 2, wa.top + (sh - H) / 2, W, H, NULL, NULL, hInst, NULL);
    }
    if (!hMain) return 1;
    g_notify = hMain;
    Crumb(L"main window created");
    CreateControls();
    Crumb(L"controls created");
    ShowPage(0);
    lstrcpyW(sStatus, L"Ready. Choose what to back up, then press START BACKUP - or Scan Only to see sizes and time first.");
    cStatus = C_TEXT;
    ResetStats();
    g_indet = 0; g_permille = 0;
    Crumb(L"before first preview");
    UpdatePreview();
    UpdateSrcInfo(0);
    UpdateButtons();
    Crumb(L"first preview ok");
    SetTimer(hMain, 1, 80, NULL);
    SetTimer(hMain, 2, 2500, NULL);
    ShowWindow(hMain, SW_SHOW);
    UpdateWindow(hMain);
    SetForegroundWindow(hMain);
    Crumb(L"window visible, entering message loop");

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(hMain, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    return 0;
}

void WINAPI WinMainCRTStartup(void)
{
    int r = AppMain();
    ExitProcess((UINT)r);
}
