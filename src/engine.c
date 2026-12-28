/* Jon Bunch Computer Repair - Portable Data Backup Utility : copy engine, jobs, logging, report */
#include "jb.h"

#define BUFSZ (1024 * 1024)
#define MAXJOBS 480

int   g_elevated;
static void EnablePriv(const WCHAR *name);
WCHAR g_outDir[MAX_PATH], g_reportPath[MAX_PATH], g_logPath[MAX_PATH];
WCHAR g_compName[64], g_userName[64], g_osName[160];
HWND  g_notify;
WCHAR g_appDir[MAX_PATH];

/* ------------------------------------------------------------------ state */
static CRITICAL_SECTION cs;
static HANDLE hRun, hThread;
static volatile LONG gState, gCancel, gPaused, gVerifying;
static EngParams P;

static u64 scanFiles, scanBytes, needBytes;
static u64 doneFiles, copiedBytes, unitsDone, unitsTotal;
static u64 okFiles, skipFiles, failFiles, cloudSkip, junkSkip, folderErrs;
static u64 verOk, verBad;
static WCHAR curFile[1024];
static WCHAR gMsg[300];
static int   g_fat32;
static SYSTEMTIME tStart, tEnd;
static DWORD tickStart, tickEnd;

typedef struct {
    WCHAR label[80];
    WCHAR src[1024];
    WCHAR dst[1024];
    WCHAR pat[200];
    int   recursive;
    u64   files, bytes, failed, skipped;
    u64   sFiles, sBytes;      /* found during the scan */
} Job;

static Job *jobs;
static int  nJobs;

static WCHAR gPhase[120];
static SrcInfo gSrc;
static u64 gSpeed;
static WCHAR *g_snap;
static int g_snapOk;
static SB gAlerts;

typedef struct { WCHAR label[160]; u64 files, bytes; } BigDir;
#define NBIG 12
static BigDir big[NBIG];
static int nBig;

static BYTE  *ioBuf;
static WCHAR *scrA, *scrB, *scrC;

/* ------------------------------------------------------------------ CRC32 */
static DWORD crcTab[256];
static void CrcInit(void)
{
    DWORD i, k, c;
    for (i = 0; i < 256; i++) {
        c = i;
        for (k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320UL ^ (c >> 1)) : (c >> 1);
        crcTab[i] = c;
    }
}
static DWORD Crc(DWORD crc, const BYTE *b, DWORD n)
{
    crc = ~crc;
    while (n--) crc = crcTab[(crc ^ *b++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

/* ------------------------------------------------------------------ logging */
static HANDLE hLog = INVALID_HANDLE_VALUE;
#define LOGQ_CAP 32768
static WCHAR logq[LOGQ_CAP];
static int   logqLen;
static WCHAR *errBuf;
static int    errLen, errCount;
#define ERRBUF_CAP 250000
static int    infoCount;

static WCHAR  lineBuf[4600];
static char   utfBuf[20000];

/* lvl: 0 info, 1 warning, 2 error */
static void Logf(int lvl, const WCHAR *a, const WCHAR *b)
{
    SYSTEMTIME st; DWORD wr; int n, ql;
    EnterCriticalSection(&cs);
    GetLocalTime(&st);
    wsprintfW(lineBuf, L"[%02d:%02d:%02d] %s", st.wHour, st.wMinute, st.wSecond,
              lvl == 2 ? L"ERROR: " : (lvl == 1 ? L"Note: " : L""));
    if (a) WCat(lineBuf, a, 4000);
    if (b) WCat(lineBuf, b, 4400);
    if (lvl == 2) {
        errCount++;
        if (errBuf) {
            int need = WLen(lineBuf) + 2;
            if (errLen + need < ERRBUF_CAP) {
                lstrcpyW(errBuf + errLen, lineBuf);
                errLen += need - 1;
                errBuf[errLen - 1] = L'\n';
                errBuf[errLen] = 0;
            }
        }
    }
    if (hLog != INVALID_HANDLE_VALUE) {
        WCat(lineBuf, L"\r\n", 4590);
        n = WideCharToMultiByte(CP_UTF8, 0, lineBuf, -1, utfBuf, sizeof(utfBuf), NULL, NULL);
        if (n > 1) WriteFile(hLog, utfBuf, (DWORD)(n - 1), &wr, NULL);
        lineBuf[WLen(lineBuf) - 2] = 0;
    }
    ql = WLen(lineBuf);
    if (logqLen + ql + 2 < LOGQ_CAP) {
        lstrcpyW(logq + logqLen, lineBuf);
        logqLen += ql;
        logq[logqLen++] = L'\r';
        logq[logqLen++] = L'\n';
        logq[logqLen] = 0;
    }
    LeaveCriticalSection(&cs);
}

static void LogErrCode(const WCHAR *what, const WCHAR *path, DWORD code)
{
    WCHAR e[300], m[PATHMAX + 400];
    ErrText(code, e, 300);
    lstrcpyW(m, what);
    WCat(m, path, PATHMAX + 380);
    WCat(m, L"  -  ", PATHMAX + 390);
    WCat(m, e, PATHMAX + 399);
    Logf(2, m, NULL);
}

int E_DrainLog(WCHAR *buf, int cap)
{
    int n;
    EnterCriticalSection(&cs);
    n = logqLen;
    if (n >= cap) n = cap - 1;
    CopyMemory(buf, logq, n * sizeof(WCHAR));
    buf[n] = 0;
    if (n < logqLen) MoveMemory(logq, logq + n, (logqLen - n + 1) * sizeof(WCHAR));
    logqLen -= n;
    logq[logqLen] = 0;
    LeaveCriticalSection(&cs);
    return n;
}

static void SetCur(const WCHAR *p)
{
    EnterCriticalSection(&cs);
    lstrcpynW(curFile, p, 1024);
    LeaveCriticalSection(&cs);
}

static void Prog(i64 copied, i64 units)
{
    EnterCriticalSection(&cs);
    copiedBytes += (u64)copied;
    unitsDone += (u64)units;
    LeaveCriticalSection(&cs);
}

/* ------------------------------------------------------------------ paths */
/* use \\?\ prefix for very long paths; tmp is a PATHMAX scratch buffer */
static const WCHAR *LPth(const WCHAR *p, WCHAR *tmp)
{
    if (WLen(p) < 240) return p;
    if (p[0] == L'\\' && p[1] == L'\\' && p[2] == L'?') return p;
    if (p[0] == L'\\' && p[1] == L'\\') {
        WCopy(tmp, L"\\\\?\\UNC\\", PATHMAX);
        WCat(tmp, p + 2, PATHMAX);
    } else {
        WCopy(tmp, L"\\\\?\\", PATHMAX);
        WCat(tmp, p, PATHMAX);
    }
    return tmp;
}

static int IsDir(const WCHAR *p)
{
    DWORD a = GetFileAttributesW(LPth(p, scrA));
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static int EnsureDir(WCHAR *path)
{
    DWORD e; int i;
    if (IsDir(path)) return 1;
    if (CreateDirectoryW(LPth(path, scrA), NULL)) return 1;
    e = GetLastError();
    if (e == ERROR_ALREADY_EXISTS) return 1;
    if (e == ERROR_PATH_NOT_FOUND) {
        for (i = WLen(path) - 1; i > 2; i--) {
            if (path[i] == L'\\') {
                int ok;
                path[i] = 0;
                ok = EnsureDir(path);
                path[i] = L'\\';
                if (!ok) return 0;
                if (CreateDirectoryW(LPth(path, scrA), NULL)) return 1;
                return GetLastError() == ERROR_ALREADY_EXISTS;
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ known folders */
const WCHAR *E_ItemName(int item)
{
    switch (item) {
    case IT_DOCS:  return L"Documents";
    case IT_PICS:  return L"Pictures";
    case IT_DOWN:  return L"Downloads";
    case IT_VIDS:  return L"Videos";
    case IT_DESK:  return L"Desktop";
    case IT_MUSIC: return L"Music";
    }
    return L"";
}

typedef HRESULT (WINAPI *PFN_GKFP)(const GUID *, DWORD, HANDLE, PWSTR *);

static int SpecialFolder(int csidl, WCHAR *out)
{
    out[0] = 0;
    if (SHGetFolderPathW(NULL, csidl, NULL, 0, out) == S_OK && out[0]) return 1;
    out[0] = 0;
    return 0;
}

int E_GetFolder(int item, WCHAR *out)
{
    int csidl = -1;
    out[0] = 0;
    switch (item) {
    case IT_DOCS:  csidl = 0x05; break;
    case IT_PICS:  csidl = 0x27; break;
    case IT_VIDS:  csidl = 0x0E; break;
    case IT_DESK:  csidl = 0x10; break;
    case IT_MUSIC: csidl = 0x0D; break;
    case IT_DOWN: {
        HMODULE sh = GetModuleHandleW(L"shell32.dll");
        PFN_GKFP f = sh ? (PFN_GKFP)GetProcAddress(sh, "SHGetKnownFolderPath") : NULL;
        if (f) {
            static const GUID fid = { 0x374DE290, 0x123F, 0x4565, { 0x91, 0x64, 0x39, 0xC4, 0x92, 0x5E, 0x46, 0x7E } };
            PWSTR p = NULL;
            if (f(&fid, 0, NULL, &p) == S_OK && p) {
                lstrcpynW(out, p, MAX_PATH);
                CoTaskMemFree(p);
                return 1;
            }
        }
        break;
    }
    }
    if (csidl >= 0 && SpecialFolder(csidl, out)) return 1;
    /* fallback: profile\Name */
    if (SpecialFolder(0x28, out)) {
        WCatPath(out, E_ItemName(item), MAX_PATH);
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ folder lists */
typedef WCHAR NameT[128];

static NameT *ListDirs(const WCHAR *dir, int *count)
{
    NameT *arr = (NameT *)MAlloc(sizeof(NameT) * 256);
    WIN32_FIND_DATAW fd; HANDLE h; int n = 0;
    WCHAR *pat = (WCHAR *)MAlloc(sizeof(WCHAR) * (PATHMAX + 8));
    WCopy(pat, dir, PATHMAX);
    WCatPath(pat, L"*", PATHMAX);
    h = FindFirstFileExW(LPth(pat, scrC), (FINDEX_INFO_LEVELS)1, &fd, FindExSearchNameMatch, NULL, 0);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == 0 || (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0))) continue;
            if (n < 256) { lstrcpynW(arr[n], fd.cFileName, 128); n++; }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    MFree(pat);
    *count = n;
    return arr;
}

/* ------------------------------------------------------------------ filters */
static int IsJunkFile(const WCHAR *n)
{
    static const WCHAR *exact[] = { L"thumbs.db", L"desktop.ini", L"ehthumbs.db", L"ehthumbs_vista.db",
                                    L".ds_store", L"hiberfil.sys", L"pagefile.sys", L"swapfile.sys", L"iconcache.db" };
    int i, len, dot = -1;
    for (i = 0; i < (int)(sizeof(exact) / sizeof(exact[0])); i++) if (WEqI(n, exact[i])) return 1;
    if (n[0] == L'~' && n[1] == L'$') return 1;
    len = WLen(n);
    for (i = len - 1; i >= 0; i--) if (n[i] == L'.') { dot = i; break; }
    if (dot >= 0 && (WEqI(n + dot, L".tmp") || WEqI(n + dot, L".temp"))) return 1;
    return 0;
}

static int IsJunkDir(const WCHAR *n)
{
    return WEqI(n, L"$RECYCLE.BIN") || WEqI(n, L"System Volume Information") || WEqI(n, L"RECYCLER");
}

static int MatchAny(const WCHAR *pat, const WCHAR *name)
{
    WCHAR one[64]; const WCHAR *p = pat;
    while (*p) {
        int n = 0;
        while (*p && *p != L';' && n < 63) one[n++] = *p++;
        one[n] = 0;
        if (n && PathMatchSpecW(name, one)) return 1;
        if (*p == L';') p++;
    }
    return 0;
}

static int Identical(const WCHAR *dstF, const WIN32_FIND_DATAW *fd)
{
    WIN32_FILE_ATTRIBUTE_DATA a; u64 t1, t2, diff;
    if (!GetFileAttributesExW(LPth(dstF, scrA), GetFileExInfoStandard, &a)) return 0;
    if (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return 0;
    if (a.nFileSizeHigh != fd->nFileSizeHigh || a.nFileSizeLow != fd->nFileSizeLow) return 0;
    t1 = ((u64)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime;
    t2 = ((u64)fd->ftLastWriteTime.dwHighDateTime << 32) | fd->ftLastWriteTime.dwLowDateTime;
    diff = t1 > t2 ? t1 - t2 : t2 - t1;
    return diff <= 20000000ULL;   /* 2 seconds (FAT resolution) */
}

static void WaitRun(void)
{
    while (!gCancel && WaitForSingleObject(hRun, 200) == WAIT_TIMEOUT) { }
}

/* ------------------------------------------------------------------ copy one file */
#define CLOUD_MASK (0x00001000 | 0x00040000 | 0x00400000)

/* returns 0 ok, 1 skipped (identical), 2 failed, 3 cancelled */
static int CopyOne(Job *j, const WCHAR *srcF, const WCHAR *dstF, const WIN32_FIND_DATAW *fd)
{
    u64 size = ((u64)fd->nFileSizeHigh << 32) | fd->nFileSizeLow;
    u64 target = size * (P.verify ? 2 : 1);
    int attempt, result = 2;
    u64 acc = 0;       /* progress units accounted for this file */
    u64 accCopied = 0;

    SetCur(srcF);
    gVerifying = 0;

    if (g_fat32 && size > 0xFFFFFFFEULL) {
        LogErrCode(L"File is larger than 4 GB and the destination drive is FAT32: ", srcF, ERROR_FILE_TOO_LARGE);
        j->failed++; failFiles++; doneFiles++;
        Prog(0, (i64)target);
        return 2;
    }
    if (P.incremental && Identical(dstF, fd)) {
        j->skipped++;
        EnterCriticalSection(&cs); skipFiles++; doneFiles++; LeaveCriticalSection(&cs);
        Prog(0, (i64)target);
        return 1;
    }

    for (attempt = 0; attempt < 2 && !gCancel; attempt++) {
        HANDLE hs, hd;
        DWORD rd, wr, crc = 0, crc2 = 0, err;
        u64 total = 0, total2 = 0;
        int failed = 0;

        if (attempt > 0) {                      /* roll back progress of the failed attempt */
            Prog(-(i64)accCopied, -(i64)acc);
            acc = 0; accCopied = 0;
        }

        hs = CreateFileW(LPth(srcF, scrA), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                         OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN | (g_elevated ? FILE_FLAG_BACKUP_SEMANTICS : 0), NULL);
        if (hs == INVALID_HANDLE_VALUE) {
            err = GetLastError();
            if (err == ERROR_SHARING_VIOLATION && attempt == 0) { Sleep(500); continue; }
            LogErrCode(L"Could not read (in use or no permission): ", srcF, err);
            break;
        }
        SetFileAttributesW(LPth(dstF, scrB), FILE_ATTRIBUTE_NORMAL);
        hd = CreateFileW(LPth(dstF, scrB), GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
        if (hd == INVALID_HANDLE_VALUE) {
            LogErrCode(L"Could not create destination file: ", dstF, GetLastError());
            CloseHandle(hs);
            break;
        }

        for (;;) {
            WaitRun();
            if (gCancel) { failed = 2; break; }
            if (!ReadFile(hs, ioBuf, BUFSZ, &rd, NULL)) {
                LogErrCode(L"Read error: ", srcF, GetLastError());
                failed = 1; break;
            }
            if (rd == 0) break;
            crc = Crc(crc, ioBuf, rd);
            if (!WriteFile(hd, ioBuf, rd, &wr, NULL) || wr != rd) {
                err = GetLastError();
                LogErrCode(L"Write error: ", dstF, err);
                if (err == ERROR_DISK_FULL || err == ERROR_HANDLE_DISK_FULL) {
                    lstrcpyW(gMsg, L"The destination drive ran out of free space.");
                    gCancel = 1; SetEvent(hRun);
                }
                failed = 1; break;
            }
            total += rd;
            Prog((i64)rd, (i64)rd); acc += rd; accCopied += rd;
        }

        if (!failed) {
            SetFileTime(hd, &fd->ftCreationTime, &fd->ftLastAccessTime, &fd->ftLastWriteTime);
        }
        CloseHandle(hd);
        CloseHandle(hs);

        if (failed) {
            DeleteFileW(LPth(dstF, scrB));
            Prog(-(i64)accCopied, -(i64)acc); acc = 0; accCopied = 0;
            if (failed == 2) { result = 3; break; }
            if (gCancel) break;
            continue;
        }

        SetFileAttributesW(LPth(dstF, scrB), fd->dwFileAttributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE));

        if (P.verify) {
            HANDLE hv;
            gVerifying = 1;
            hv = CreateFileW(LPth(dstF, scrB), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
            if (hv == INVALID_HANDLE_VALUE) {
                failed = 1;
                LogErrCode(L"Verification could not reopen: ", dstF, GetLastError());
            } else {
                for (;;) {
                    WaitRun();
                    if (gCancel) { failed = 2; break; }
                    if (!ReadFile(hv, ioBuf, BUFSZ, &rd, NULL)) { failed = 1; break; }
                    if (rd == 0) break;
                    crc2 = Crc(crc2, ioBuf, rd);
                    total2 += rd;
                    Prog(0, (i64)rd); acc += rd;
                }
                CloseHandle(hv);
            }
            gVerifying = 0;
            if (failed == 2) { result = 3; break; }
            if (!failed && (crc2 != crc || total2 != total)) {
                failed = 1;
                EnterCriticalSection(&cs); verBad++; LeaveCriticalSection(&cs);
                Logf(2, L"Verification mismatch (will retry): ", dstF);
            }
            if (failed) {
                DeleteFileW(LPth(dstF, scrB));
                continue;
            }
            EnterCriticalSection(&cs); verOk++; LeaveCriticalSection(&cs);
        }

        EnterCriticalSection(&cs);
        okFiles++; doneFiles++;
        LeaveCriticalSection(&cs);
        j->files++; j->bytes += total;
        if (acc < target) Prog(0, (i64)(target - acc));
        return 0;
    }

    if (result == 3) return 3;
    /* failed permanently */
    EnterCriticalSection(&cs); failFiles++; doneFiles++; LeaveCriticalSection(&cs);
    j->failed++;
    if (acc < target) Prog(0, (i64)(target - acc));
    return 2;
}

/* ------------------------------------------------------------------ directory walker */
/* phase 0 = scan (count), phase 1 = copy */
static void AddBig(const WCHAR *label, const WCHAR *nm, u64 files, u64 bytes)
{
    int i, k;
    if (bytes == 0) return;
    if (nBig == NBIG && bytes <= big[NBIG - 1].bytes) return;
    k = nBig < NBIG ? nBig++ : NBIG - 1;
    for (i = k; i > 0 && big[i - 1].bytes < bytes; i--) big[i] = big[i - 1];
    lstrcpynW(big[i].label, label, 100);
    WCat(big[i].label, L"  \\  ", 160);
    WCat(big[i].label, nm, 160);
    big[i].files = files; big[i].bytes = bytes;
}

static void Walk(Job *j, WCHAR *src, WCHAR *dst, int phase, int depth)
{
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int sl = WLen(src), dl = WLen(dst), made = 0;
    DWORD e;

    WCopy(scrC, src, PATHMAX);
    WCatPath(scrC, L"*", PATHMAX);
    h = FindFirstFileExW(LPth(scrC, scrA), (FINDEX_INFO_LEVELS)1, &fd, FindExSearchNameMatch, NULL, 2 /*LARGE_FETCH*/);
    if (h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_INVALID_PARAMETER)
        h = FindFirstFileExW(LPth(scrC, scrA), (FINDEX_INFO_LEVELS)0, &fd, FindExSearchNameMatch, NULL, 0);
    if (h == INVALID_HANDLE_VALUE) {
        e = GetLastError();
        if (phase == 0 && e != ERROR_FILE_NOT_FOUND) {
            LogErrCode(L"Cannot open folder: ", src, e);
            folderErrs++;
        }
        return;
    }
    do {
        const WCHAR *nm = fd.cFileName;
        int nl;
        if (gCancel) break;
        if (nm[0] == L'.' && (nm[1] == 0 || (nm[1] == L'.' && nm[2] == 0))) continue;
        nl = WLen(nm);
        if (sl + 1 + nl >= PATHMAX - 8 || dl + 1 + nl >= PATHMAX - 8) {
            if (phase == 0) Logf(2, L"Path too long, skipped: ", nm);
            continue;
        }

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!j->recursive) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                if (fd.dwFileAttributes & CLOUD_MASK) {          /* OneDrive placeholder folder, not a junction */
                    if (P.skipCloud) { if (phase == 0) cloudSkip++; continue; }
                } else {
                    if (phase == 0) { src[sl] = L'\\'; lstrcpyW(src + sl + 1, nm); Logf(1, L"Skipped link/junction folder: ", src); src[sl] = 0; }
                    continue;
                }
            }
            if (P.skipJunk && IsJunkDir(nm)) { if (phase == 0) junkSkip++; continue; }
            src[sl] = L'\\'; lstrcpyW(src + sl + 1, nm);
            dst[dl] = L'\\'; lstrcpyW(dst + dl + 1, nm);
            if (phase == 1 && !j->pat[0]) EnsureDir(dst);
            {
                u64 f0 = scanFiles, b0 = scanBytes;
                Walk(j, src, dst, phase, depth + 1);
                if (phase == 0 && depth == 0 && P.scanOnly) AddBig(j->label, nm, scanFiles - f0, scanBytes - b0);
            }
            src[sl] = 0; dst[dl] = 0;
        } else {
            u64 size = ((u64)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            if (j->pat[0] && !MatchAny(j->pat, nm)) continue;
            if (P.skipJunk && IsJunkFile(nm)) { if (phase == 0) junkSkip++; continue; }
            if (P.skipCloud && (fd.dwFileAttributes & CLOUD_MASK)) {
                if (phase == 0) {
                    cloudSkip++;
                    if (cloudSkip <= 25) { src[sl] = L'\\'; lstrcpyW(src + sl + 1, nm); Logf(1, L"Cloud-only file (not stored on this PC), skipped: ", src); src[sl] = 0; }
                }
                continue;
            }
            src[sl] = L'\\'; lstrcpyW(src + sl + 1, nm);
            dst[dl] = L'\\'; lstrcpyW(dst + dl + 1, nm);
            if (phase == 0) {
                EnterCriticalSection(&cs);
                scanFiles++; scanBytes += size;
                LeaveCriticalSection(&cs);
                j->sFiles++; j->sBytes += size;
                if (!(P.incremental && Identical(dst, &fd))) needBytes += size;
                if ((scanFiles & 1023) == 0) SetCur(src);
            } else {
                if (!made) {
                    dst[dl] = 0;
                    if (!EnsureDir(dst)) {
                        LogErrCode(L"Cannot create destination folder: ", dst, GetLastError());
                    }
                    dst[dl] = L'\\';
                    made = 1;
                }
                if (CopyOne(j, src, dst, &fd) == 3) { src[sl] = 0; dst[dl] = 0; break; }
            }
            src[sl] = 0; dst[dl] = 0;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* ------------------------------------------------------------------ job building */
static Job *NewJob(const WCHAR *label, const WCHAR *src, const WCHAR *dst, const WCHAR *pat, int recursive, int mustExist)
{
    Job *j;
    if (!IsDir(src)) {
        if (mustExist) Logf(0, L"Folder not found, skipped: ", src);
        return NULL;
    }
    if (nJobs >= MAXJOBS) return NULL;
    j = &jobs[nJobs++];
    lstrcpynW(j->label, label, 80);
    lstrcpynW(j->src, src, 1024);
    lstrcpynW(j->dst, dst, 1024);
    lstrcpynW(j->pat, pat ? pat : L"", 200);
    j->recursive = recursive;
    return j;
}

typedef struct { WCHAR a[1024], b[1024], c[1024], d[1024], l[160]; } TMP;

static void Lbl(WCHAR *out, const WCHAR *user, const WCHAR *what)
{
    out[0] = 0;
    if (user && user[0]) { lstrcpynW(out, user, 60); WCat(out, L" / ", 160); }
    WCat(out, what, 160);
}

static void AddChromium(TMP *t, const WCHAR *local, const WCHAR *rel, const WCHAR *brand, const WCHAR *outBase, const WCHAR *user)
{
    int n, i; NameT *names;
    WCopy(t->a, local, 1024); WCatPath(t->a, rel, 1024);
    if (!IsDir(t->a)) return;
    names = ListDirs(t->a, &n);
    for (i = 0; i < n; i++) {
        if (WEqI(names[i], L"Default") || WStartsI(names[i], L"Profile ")) {
            WCopy(t->b, t->a, 1024); WCatPath(t->b, names[i], 1024);
            WCopy(t->c, outBase, 1024); WCatPath(t->c, L"Browser Bookmarks", 1024);
            WCatPath(t->c, brand, 1024); WCatPath(t->c, names[i], 1024);
            Lbl(t->l, user, brand); WCat(t->l, L" bookmarks", 160);
            NewJob(t->l, t->b, t->c, L"Bookmarks;Bookmarks.bak", 0, 0);
        }
    }
    MFree(names);
}

static void AddBookmarkJobs(TMP *t, const WCHAR *local, const WCHAR *roam, const WCHAR *fav, const WCHAR *outBase, const WCHAR *user)
{
    int n, i; NameT *names;
    /* Internet Explorer / Edge legacy favorites */
    if (fav && fav[0]) {
        WCopy(t->c, outBase, 1024); WCatPath(t->c, L"Browser Bookmarks", 1024); WCatPath(t->c, L"Internet Explorer Favorites", 1024);
        Lbl(t->l, user, L"IE Favorites");
        NewJob(t->l, fav, t->c, NULL, 1, 0);
    }
    AddChromium(t, local, L"Google\\Chrome\\User Data", L"Chrome", outBase, user);
    AddChromium(t, local, L"Microsoft\\Edge\\User Data", L"Edge", outBase, user);
    AddChromium(t, local, L"BraveSoftware\\Brave-Browser\\User Data", L"Brave", outBase, user);
    /* Firefox */
    WCopy(t->a, roam, 1024); WCatPath(t->a, L"Mozilla\\Firefox", 1024);
    if (IsDir(t->a)) {
        WCopy(t->c, outBase, 1024); WCatPath(t->c, L"Browser Bookmarks", 1024); WCatPath(t->c, L"Firefox", 1024);
        Lbl(t->l, user, L"Firefox profile list");
        NewJob(t->l, t->a, t->c, L"profiles.ini", 0, 0);
        WCopy(t->b, t->a, 1024); WCatPath(t->b, L"Profiles", 1024);
        names = ListDirs(t->b, &n);
        for (i = 0; i < n; i++) {
            WCopy(t->d, t->b, 1024); WCatPath(t->d, names[i], 1024);
            WCopy(t->c, outBase, 1024); WCatPath(t->c, L"Browser Bookmarks", 1024); WCatPath(t->c, L"Firefox", 1024); WCatPath(t->c, names[i], 1024);
            Lbl(t->l, user, L"Firefox bookmarks");
            NewJob(t->l, t->d, t->c, L"places.sqlite;favicons.sqlite", 0, 0);
            WCopy(t->d, t->b, 1024); WCatPath(t->d, names[i], 1024); WCatPath(t->d, L"bookmarkbackups", 1024);
            WCatPath(t->c, L"bookmarkbackups", 1024);
            Lbl(t->l, user, L"Firefox bookmark backups");
            NewJob(t->l, t->d, t->c, NULL, 1, 0);
        }
        MFree(names);
    }
}

static void AddMailJobs(TMP *t, const WCHAR *local, const WCHAR *roam, const WCHAR *docs, int docsSelected, const WCHAR *outBase, const WCHAR *user)
{
    /* Outlook PST files (default locations) */
    WCopy(t->a, local, 1024); WCatPath(t->a, L"Microsoft\\Outlook", 1024);
    WCopy(t->c, outBase, 1024); WCatPath(t->c, L"Email", 1024); WCatPath(t->c, L"Outlook", 1024);
    Lbl(t->l, user, L"Outlook data files");
    NewJob(t->l, t->a, t->c, L"*.pst", 1, 0);
    if (!docsSelected && docs && docs[0]) {
        WCopy(t->a, docs, 1024); WCatPath(t->a, L"Outlook Files", 1024);
        WCopy(t->c, outBase, 1024); WCatPath(t->c, L"Email", 1024); WCatPath(t->c, L"Outlook Files", 1024);
        Lbl(t->l, user, L"Outlook Files folder");
        NewJob(t->l, t->a, t->c, L"*.pst", 1, 0);
    }
    WCopy(t->a, roam, 1024); WCatPath(t->a, L"Microsoft\\Signatures", 1024);
    WCopy(t->c, outBase, 1024); WCatPath(t->c, L"Email", 1024); WCatPath(t->c, L"Outlook Signatures", 1024);
    Lbl(t->l, user, L"Outlook signatures");
    NewJob(t->l, t->a, t->c, NULL, 1, 0);
    WCopy(t->a, roam, 1024); WCatPath(t->a, L"Thunderbird", 1024);
    WCopy(t->c, outBase, 1024); WCatPath(t->c, L"Email", 1024); WCatPath(t->c, L"Thunderbird", 1024);
    Lbl(t->l, user, L"Thunderbird mail");
    NewJob(t->l, t->a, t->c, NULL, 1, 0);
    WCopy(t->a, local, 1024); WCatPath(t->a, L"Microsoft\\Windows Live Mail", 1024);
    WCopy(t->c, outBase, 1024); WCatPath(t->c, L"Email", 1024); WCatPath(t->c, L"Windows Live Mail", 1024);
    Lbl(t->l, user, L"Windows Live Mail");
    NewJob(t->l, t->a, t->c, NULL, 1, 0);
}

static const int kItems[6] = { IT_DOCS, IT_PICS, IT_DOWN, IT_VIDS, IT_DESK, IT_MUSIC };

static void BuildForProfile(const WCHAR *root, int isCur, const WCHAR *user, const WCHAR *outBase)
{
    TMP *t = (TMP *)MAlloc(sizeof(TMP));
    WCHAR local[MAX_PATH], roam[MAX_PATH], fav[MAX_PATH], docs[MAX_PATH];
    int i;

    docs[0] = 0;
    for (i = 0; i < 6; i++) {
        int bit = kItems[i];
        WCHAR src[MAX_PATH];
        if (isCur) E_GetFolder(bit, src);
        else { WCopy(src, root, MAX_PATH); WCatPath(src, E_ItemName(bit), MAX_PATH); }
        if (bit == IT_DOCS) lstrcpyW(docs, src);
        if (!(P.items & bit)) continue;
        WCopy(t->b, outBase, 1024); WCatPath(t->b, E_ItemName(bit), 1024);
        Lbl(t->l, user, E_ItemName(bit));
        NewJob(t->l, src, t->b, NULL, 1, 1);
        if (!isCur && bit != IT_DOWN) {                /* OneDrive-redirected folders of other users */
            int n, k; NameT *names = ListDirs(root, &n);
            for (k = 0; k < n; k++) {
                if (WStartsI(names[k], L"OneDrive")) {
                    WCopy(t->a, root, 1024); WCatPath(t->a, names[k], 1024); WCatPath(t->a, E_ItemName(bit), 1024);
                    Lbl(t->l, user, E_ItemName(bit)); WCat(t->l, L" (OneDrive)", 160);
                    NewJob(t->l, t->a, t->b, NULL, 1, 0);
                }
            }
            MFree(names);
        }
    }
    if (P.items & (IT_BOOK | IT_MAIL)) {
        if (isCur) {
            if (!SpecialFolder(0x1C, local)) local[0] = 0;
            if (!SpecialFolder(0x1A, roam)) roam[0] = 0;
            if (!SpecialFolder(0x06, fav)) fav[0] = 0;
        } else {
            WCopy(local, root, MAX_PATH); WCatPath(local, L"AppData\\Local", MAX_PATH);
            WCopy(roam, root, MAX_PATH);  WCatPath(roam, L"AppData\\Roaming", MAX_PATH);
            WCopy(fav, root, MAX_PATH);   WCatPath(fav, L"Favorites", MAX_PATH);
        }
        if (P.items & IT_BOOK) AddBookmarkJobs(t, local, roam, fav, outBase, user);
        if (P.items & IT_MAIL) AddMailJobs(t, local, roam, docs, (P.items & IT_DOCS) != 0, outBase, user);
    }
    MFree(t);
}

/* ------------------------------------------------------------------ source detection (safe on the UI thread) */
static int DirOK(const WCHAR *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static int ProfileLike(const WCHAR *dir)
{
    static const WCHAR *probe[] = { L"NTUSER.DAT", L"Documents", L"Desktop", L"AppData", L"Pictures", L"Downloads", L"My Documents" };
    WCHAR t[MAX_PATH]; int i;
    for (i = 0; i < 7; i++) {
        lstrcpynW(t, dir, MAX_PATH); WCatPath(t, probe[i], MAX_PATH);
        if (GetFileAttributesW(t) != INVALID_FILE_ATTRIBUTES) return 1;
    }
    return 0;
}

static int SkipProfileName(const WCHAR *n)
{
    return WEqI(n, L"Public") || WEqI(n, L"Default") || WEqI(n, L"Default User") || WEqI(n, L"All Users") ||
           WEqI(n, L"WDAGUtilityAccount") || WEqI(n, L"defaultuser0") || WEqI(n, L"defaultuser100000") || n[0] == L'$';
}

static void ListProfiles(const WCHAR *usersDir, SrcInfo *si)
{
    WIN32_FIND_DATAW fd; HANDLE h; WCHAR pat[MAX_PATH], full[MAX_PATH];
    lstrcpynW(pat, usersDir, MAX_PATH); WCatPath(pat, L"*", MAX_PATH);
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (fd.cFileName[0] == L'.') continue;
        if (SkipProfileName(fd.cFileName)) continue;
        lstrcpynW(full, usersDir, MAX_PATH); WCatPath(full, fd.cFileName, MAX_PATH);
        if (!ProfileLike(full)) continue;
        if (si->n < 48) { lstrcpynW(si->names[si->n], fd.cFileName, 64); si->n++; }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

int E_DetectSource(const WCHAR *path, SrcInfo *si)
{
    WCHAR p[MAX_PATH], t[MAX_PATH]; int n, k;
    ZeroMemory(si, sizeof(*si));
    lstrcpynW(p, path, MAX_PATH);
    n = WLen(p);
    while (n > 3 && (p[n - 1] == L'\\' || p[n - 1] == L'/')) p[--n] = 0;
    if (n == 2 && p[1] == L':') { p[2] = L'\\'; p[3] = 0; }
    if (!p[0] || !DirOK(p)) return 0;

    lstrcpyW(t, p); WCatPath(t, L"Users", MAX_PATH);               /* a drive or Windows folder that holds \Users */
    if (DirOK(t)) {
        ListProfiles(t, si);
        if (si->n) { si->kind = 1; lstrcpyW(si->usersDir, t); return 1; }
    }
    for (k = WLen(p) - 1; k >= 0 && p[k] != L'\\'; k--) { }
    if (k >= 0 && lstrcmpiW(p + k + 1, L"Users") == 0) {            /* the Users folder itself */
        ListProfiles(p, si);
        if (si->n) { si->kind = 1; lstrcpyW(si->usersDir, p); return 1; }
    }
    if (k > 0 && p[k + 1] && ProfileLike(p)) {                     /* one user's profile folder */
        si->kind = 2; lstrcpyW(si->single, p);
        lstrcpynW(si->names[0], p + k + 1, 64); si->n = 1;
        lstrcpyW(si->usersDir, p);
        if (k == 2) si->usersDir[3] = 0; else si->usersDir[k] = 0;
        return 2;
    }
    return 0;
}

static void DriveOf(const WCHAR *path, WCHAR *out)
{
    out[0] = 0;
    if (path[0] && path[1] == L':') {
        out[0] = (path[0] >= L'a' && path[0] <= L'z') ? (WCHAR)(path[0] - 32) : path[0];
        out[1] = L':'; out[2] = 0;
    }
}

static void BuildBackupJobs(const WCHAR *out)
{
    WCHAR cur[MAX_PATH];
    if (P.srcMode == 1) {                              /* another drive / offline Windows install */
        int i;
        for (i = 0; i < gSrc.n; i++) {
            WCHAR root[MAX_PATH], base[MAX_PATH];
            if (gSrc.kind == 2) lstrcpyW(root, gSrc.single);
            else { lstrcpyW(root, gSrc.usersDir); WCatPath(root, gSrc.names[i], MAX_PATH); }
            WCopy(base, out, MAX_PATH); WCatPath(base, gSrc.names[i], MAX_PATH);
            Logf(0, L"Profile found: ", root);
            BuildForProfile(root, 0, gSrc.names[i], base);
        }
        return;
    }
    if (!SpecialFolder(0x28, cur)) cur[0] = 0;
    if (!P.allProfiles) {
        BuildForProfile(cur, 1, NULL, out);
        return;
    }
    {
        WCHAR parent[MAX_PATH]; int n, i, k; NameT *names;
        lstrcpyW(parent, cur);
        for (k = WLen(parent) - 1; k > 0; k--) if (parent[k] == L'\\') { parent[k] = 0; break; }
        names = ListDirs(parent, &n);
        for (i = 0; i < n; i++) {
            WCHAR root[MAX_PATH], base[MAX_PATH];
            if (SkipProfileName(names[i])) continue;
            WCopy(root, parent, MAX_PATH); WCatPath(root, names[i], MAX_PATH);
            WCopy(base, out, MAX_PATH);   WCatPath(base, names[i], MAX_PATH);
            Logf(0, L"Profile found: ", root);
            BuildForProfile(root, WEqI(root, cur), names[i], base);
        }
        MFree(names);
    }
}

static void BuildRestoreJobs(void)
{
    int i;
    TMP *t = (TMP *)MAlloc(sizeof(TMP));
    for (i = 0; i < 6; i++) {
        int bit = kItems[i];
        WCopy(t->a, P.restoreSrc, 1024); WCatPath(t->a, E_ItemName(bit), 1024);
        if (!IsDir(t->a)) continue;
        if (P.restoreDst[0]) { WCopy(t->b, P.restoreDst, 1024); WCatPath(t->b, E_ItemName(bit), 1024); }
        else E_GetFolder(bit, t->b);
        NewJob(E_ItemName(bit), t->a, t->b, NULL, 1, 1);
    }
    MFree(t);
}

/* ------------------------------------------------------------------ report (HTML) */
static void SBRow(SB *s, const WCHAR *k, const WCHAR *v)
{
    SBA(s, L"<tr><th>"); SBE(s, k); SBA(s, L"</th><td>"); SBE(s, v); SBA(s, L"</td></tr>\n");
}
static void SBRowOpt(SB *s, const WCHAR *k, const WCHAR *v)
{
    if (v && v[0]) SBRow(s, k, v);
}

static void Base64(SB *s, const BYTE *d, DWORD n)
{
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    DWORD i;
    for (i = 0; i < n; i += 3) {
        DWORD v = (DWORD)d[i] << 16;
        if (i + 1 < n) v |= (DWORD)d[i + 1] << 8;
        if (i + 2 < n) v |= d[i + 2];
        SBC(s, (WCHAR)T[(v >> 18) & 63]);
        SBC(s, (WCHAR)T[(v >> 12) & 63]);
        SBC(s, i + 1 < n ? (WCHAR)T[(v >> 6) & 63] : L'=');
        SBC(s, i + 2 < n ? (WCHAR)T[v & 63] : L'=');
    }
}

static void StampStr(const SYSTEMTIME *st, WCHAR *out)
{
    wsprintfW(out, L"%04d-%02d-%02d  %02d:%02d:%02d", st->wYear, st->wMonth, st->wDay, st->wHour, st->wMinute, st->wSecond);
}

static void AddLi(SB *s, const WCHAR *t)
{
    SBA(s, L"<li>"); SBE(s, t); SBA(s, L"</li>\n");
}

static void AddAlert(const WCHAR *t) { AddLi(&gAlerts, t); }

/* optional text the technician keeps next to the program: printed above the signature lines */
static void ReadTerms(SB *s)
{
    WCHAR path[MAX_PATH], *w; HANDLE h; char buf[8001]; DWORD got = 0; int wl, i;
    lstrcpyW(path, g_appDir); WCatPath(path, L"JonBunch_Report_Terms.txt", MAX_PATH);
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    if (!ReadFile(h, buf, 8000, &got, NULL)) got = 0;
    CloseHandle(h);
    if (got == 0) return;
    buf[got] = 0;
    wl = MultiByteToWideChar(CP_UTF8, 0, buf, (int)got, NULL, 0);
    w = (WCHAR *)MAlloc(((size_t)wl + 2) * sizeof(WCHAR));
    MultiByteToWideChar(CP_UTF8, 0, buf, (int)got, w, wl);
    SBA(s, L"<div class=\"terms\">");
    for (i = 0; w[i]; i++) {
        if (i == 0 && w[i] == 0xFEFF) continue;
        if (w[i] == L'\r') continue;
        if (w[i] == L'\n') SBA(s, L"<br>\n");
        else { WCHAR one[2]; one[0] = w[i]; one[1] = 0; SBE(s, one); }
    }
    SBA(s, L"</div>\n");
    MFree(w);
}

static void WriteReport(int finalState)
{
    SB s, att; int i; WCHAR b[600], b2[100]; HANDLE h; DWORD wr; char *utf; int n;
    const WCHAR *what = P.restore ? L"Restore" : L"Backup";
    const WCHAR *status; const WCHAR *col;
    u64 secs = (u64)(tickEnd - tickStart) / 1000;
    HRSRC hr; HGLOBAL hg; const BYTE *jpg = NULL; DWORD jl = 0;
    int offline = (!P.restore && P.srcMode == 1);
    int haveCust = P.cName[0] || P.cPhone[0] || P.cTicket[0] || P.cDevice[0] || P.cTech[0] || P.cNotes[0];

    s.p = NULL; s.len = s.cap = 0; att.p = NULL; att.len = att.cap = 0;
    if (finalState == ST_CANCEL) { status = L"CANCELLED"; col = L"#e0a030"; }
    else if (finalState == ST_ERROR) { status = L"STOPPED WITH ERROR"; col = L"#e05050"; }
    else if (failFiles > 0 || verBad > 0) { status = L"COMPLETED WITH ERRORS"; col = L"#e0a030"; }
    else { status = L"COMPLETED SUCCESSFULLY"; col = L"#2ecc71"; }

    SBA(&s, L"<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>");
    SBA(&s, what); SBA(&s, L" Report - Jon Bunch Computer Repair</title>\n<style>\n"
        L"body{margin:0;background:#09162b;color:#e8f1ff;font-family:Segoe UI,Arial,sans-serif;}\n"
        L".wrap{max-width:960px;margin:0 auto;padding:0 18px 30px;}\n"
        L".head{background:#0b1e40;border-bottom:3px solid #1e90ff;padding:14px 18px;}\n"
        L".head .in{max-width:960px;margin:0 auto;display:flex;align-items:center;gap:18px;flex-wrap:wrap;}\n"
        L".head img{height:84px;}\n.head h1{margin:0;font-size:26px;letter-spacing:.5px;}\n"
        L".head p{margin:4px 0 0;color:#19d3c5;font-weight:600;}\n"
        L"h2{color:#19d3c5;border-bottom:1px solid #1e4276;padding-bottom:6px;margin-top:30px;}\n"
        L"h3{color:#9ec3f0;margin:22px 0 8px;}\n"
        L"table{border-collapse:collapse;width:100%;background:#0f2445;}\n"
        L"th,td{padding:8px 12px;border:1px solid #1e4276;text-align:left;vertical-align:top;}\n"
        L"th{background:#12305c;width:240px;color:#9ec3f0;font-weight:600;}\n"
        L"table.grid th{width:auto;} td.r,th.r{text-align:right;} td.pre{white-space:pre-wrap;}\n"
        L".badge{display:inline-block;padding:6px 16px;border-radius:20px;font-weight:700;color:#06101f;margin-top:22px;}\n"
        L".err{background:#2a1218;border:1px solid #7a2a36;padding:10px 14px;font-family:Consolas,monospace;font-size:12px;white-space:pre-wrap;word-break:break-all;}\n"
        L".attn{background:#2a2410;border:1px solid #8a6d1c;border-radius:8px;padding:4px 20px 10px;margin-top:18px;}\n"
        L".attn h2{color:#f0b030;border:0;margin:10px 0 2px;}.attn li{margin:6px 0;}\n"
        L".cols{column-count:2;column-gap:28px;font-size:12px;background:#0f2445;border:1px solid #1e4276;padding:10px 14px;}\n"
        L".cols div{break-inside:avoid;padding:1px 0;}.cols span{color:#7fa6d6;}\n"
        L".note{color:#9ec3f0;font-style:italic;}\n"
        L".terms{font-size:12px;color:#b9d0ee;border:1px solid #1e4276;padding:10px 14px;margin-top:26px;}\n"
        L"table.sig{margin-top:44px;background:none;}table.sig td{border:0;padding:0;}\n"
        L"table.sig td.ln{height:48px;border-bottom:1px solid #7fa6d6;width:48%;}table.sig td.gap{width:4%;}\n"
        L"table.sig td.cap{padding-top:5px;color:#9ec3f0;font-size:12px;}\n"
        L".foot{text-align:center;margin-top:34px;color:#19d3c5;font-weight:600;}\n"
        L"@media print{body{background:#fff;color:#000}.head{background:#0b1e40;-webkit-print-color-adjust:exact;print-color-adjust:exact}"
        L"table{background:#fff}th{background:#e6eefc;color:#0b1e40}th,td{border-color:#999}h2{color:#0b1e40}h3{color:#0b1e40}.err{background:#fff;border-color:#999}"
        L".foot{color:#0b1e40}.attn{background:#fff3cd;border-color:#b38600}.attn h2{color:#7a5a00}.cols{background:#fff;border-color:#999}.cols span{color:#444}"
        L".terms{color:#000;border-color:#999}table.sig td.ln{border-bottom-color:#000}table.sig td.cap{color:#000}.note{color:#333}}\n"
        L"</style></head><body>\n<div class=\"head\"><div class=\"in\">");

    hr = FindResourceW(NULL, L"LOGOJPG", (LPCWSTR)RT_RCDATA);
    if (hr) { hg = LoadResource(NULL, hr); jl = SizeofResource(NULL, hr); if (hg) jpg = (const BYTE *)LockResource(hg); }
    if (jpg && jl) { SBA(&s, L"<img alt=\"Jon Bunch Computer Repair\" src=\"data:image/jpeg;base64,"); Base64(&s, jpg, jl); SBA(&s, L"\">"); }
    SBA(&s, L"<div><h1>JON BUNCH COMPUTER REPAIR</h1><p>Data "); SBA(&s, what); SBA(&s, L" Report</p></div></div></div>\n<div class=\"wrap\">\n");
    SBA(&s, L"<div class=\"badge\" style=\"background:"); SBA(&s, col); SBA(&s, L"\">"); SBA(&s, status); SBA(&s, L"</div>\n");

    /* ---- needs attention */
    if (gAlerts.p && gAlerts.len) SBA(&att, gAlerts.p);
    if (g_snap && g_snap[0]) Snap_Alerts(&att, g_snap, offline);
    if (failFiles > 0) { wsprintfW(b, L"%u file(s) could not be copied - see the Problems list below.", (unsigned)failFiles); AddLi(&att, b); }
    if (verBad > 0) { wsprintfW(b, L"%u file(s) did not pass the verification check.", (unsigned)verBad); AddLi(&att, b); }
    if (cloudSkip > 0) { wsprintfW(b, L"%u cloud-only OneDrive item(s) are not stored on this PC and were not copied. Download them first if they are needed.", (unsigned)cloudSkip); AddLi(&att, b); }
    if (finalState == ST_CANCEL) AddLi(&att, L"The job was cancelled before it finished - the backup is incomplete.");
    if (att.p && att.len) {
        SBA(&s, L"<div class=\"attn\"><h2>Needs attention</h2><ul>\n"); SBA(&s, att.p); SBA(&s, L"</ul></div>\n");
    }
    MFree(att.p);

    /* ---- customer and device */
    if (haveCust) {
        SBA(&s, L"<h2>Customer &amp; Device</h2>\n<table>\n");
        SBRowOpt(&s, L"Customer", P.cName);
        SBRowOpt(&s, L"Phone", P.cPhone);
        SBRowOpt(&s, L"Ticket number", P.cTicket);
        SBRowOpt(&s, L"Device", P.cDevice);
        SBRowOpt(&s, L"Technician", P.cTech);
        if (P.cNotes[0]) { SBA(&s, L"<tr><th>Technician notes</th><td class=\"pre\">"); SBE(&s, P.cNotes); SBA(&s, L"</td></tr>\n"); }
        SBA(&s, L"</table>\n");
    }

    SBA(&s, L"<h2>Summary</h2>\n<table>\n");
    SBRow(&s, offline ? L"Computer running this tool" : L"Computer name", g_compName);
    SBRow(&s, L"Windows user", g_userName);
    SBRow(&s, L"Operating system", g_osName);
    if (!P.restore) {
        if (offline) {
            WCHAR cnt[16];
            wsprintfW(cnt, L"%d", gSrc.n);
            lstrcpyW(b, P.srcPath); lstrcatW(b, L"  -  "); lstrcatW(b, cnt); lstrcatW(b, L" user profile(s)");
            if (gSrc.n > 0) { lstrcatW(b, L": "); for (i = 0; i < gSrc.n && WLen(b) < 450; i++) { if (i) lstrcatW(b, L", "); lstrcatW(b, gSrc.names[i]); } }
            SBRow(&s, L"Source (another drive)", b);
        } else SBRow(&s, L"Source", L"This computer");
    }
    StampStr(&tStart, b); SBRow(&s, L"Started", b);
    StampStr(&tEnd, b);   SBRow(&s, L"Finished", b);
    FmtHMS(secs, b);      SBRow(&s, L"Elapsed time", b);
    SBRow(&s, P.restore ? L"Restored from" : L"Backup folder", P.restore ? P.restoreSrc : g_outDir);
    SBA(&s, L"<tr><th>Files "); SBA(&s, P.restore ? L"restored" : L"copied"); SBA(&s, L"</th><td>"); SBNum(&s, okFiles); SBA(&s, L"</td></tr>\n");
    {
        u64 tot = 0; for (i = 0; i < nJobs; i++) tot += jobs[i].bytes;
        FmtSize(tot, b); SBRow(&s, L"Data copied", b);
    }
    SBA(&s, L"<tr><th>Skipped (already up to date)</th><td>"); SBNum(&s, skipFiles); SBA(&s, L"</td></tr>\n");
    SBA(&s, L"<tr><th>Failed files</th><td>"); SBNum(&s, failFiles); SBA(&s, L"</td></tr>\n");
    SBA(&s, L"<tr><th>Cloud-only files skipped</th><td>"); SBNum(&s, cloudSkip); SBA(&s, L"</td></tr>\n");
    SBA(&s, L"<tr><th>Temp/system junk skipped</th><td>"); SBNum(&s, junkSkip); SBA(&s, L"</td></tr>\n");
    if (P.verify) {
        wsprintfW(b, L"CRC32 check on every file - %u verified OK, %u mismatches", (unsigned)verOk, (unsigned)verBad);
        SBRow(&s, L"Verification", b);
    } else SBRow(&s, L"Verification", L"Not performed");
    SBA(&s, L"</table>\n");

    SBA(&s, L"<h2>Folders</h2>\n<table class=\"grid\">\n<tr><th>Folder</th><th class=\"r\">Files</th><th class=\"r\">Size</th><th class=\"r\">Skipped</th><th class=\"r\">Failed</th></tr>\n");
    for (i = 0; i < nJobs; i++) {
        Job *j = &jobs[i];
        SBA(&s, L"<tr><td>"); SBE(&s, j->label); SBA(&s, L"</td><td class=\"r\">"); SBNum(&s, j->files);
        SBA(&s, L"</td><td class=\"r\">"); FmtSize(j->bytes, b2); SBA(&s, b2);
        SBA(&s, L"</td><td class=\"r\">"); SBNum(&s, j->skipped);
        SBA(&s, L"</td><td class=\"r\">"); SBNum(&s, j->failed); SBA(&s, L"</td></tr>\n");
    }
    if (nJobs == 0) SBA(&s, L"<tr><td colspan=\"5\">No folders were copied in this run.</td></tr>\n");
    SBA(&s, L"</table>\n");

    if (g_snap && g_snap[0]) {
        SBA(&s, L"<h2>System snapshot</h2>\n");
        if (offline) SBA(&s, L"<p class=\"note\">Operating-system details come from the customer's drive (read offline). Storage and encryption details are for the drives connected to the computer running this tool.</p>\n");
        Snap_Render(&s, g_snap);
    }

    if (errCount > 0 && errBuf) {
        SBA(&s, L"<h2>Problems ("); SBNum(&s, (u64)errCount); SBA(&s, L")</h2>\n<div class=\"err\">");
        SBE(&s, errBuf);
        if (errCount > 0 && errLen >= ERRBUF_CAP - 600) SBA(&s, L"\n... list truncated, see the log file for everything.");
        SBA(&s, L"</div>\n");
    }

    ReadTerms(&s);
    SBA(&s, L"<table class=\"sig\"><tr><td class=\"ln\"></td><td class=\"gap\"></td><td class=\"ln\"></td></tr>\n<tr><td class=\"cap\">Customer signature / date</td><td></td><td class=\"cap\">Technician");
    if (P.cTech[0]) { SBA(&s, L": "); SBE(&s, P.cTech); }
    SBA(&s, L" - signature / date</td></tr></table>\n");

    SBA(&s, L"<div class=\"foot\">"); SBA(&s, APP_URL); SBA(&s, L" &nbsp;|&nbsp; Jon Bunch Computer Repair &nbsp;|&nbsp; Rochester, NY</div>\n</div></body></html>\n");

    n = WideCharToMultiByte(CP_UTF8, 0, s.p, -1, NULL, 0, NULL, NULL);
    utf = (char *)MAlloc((size_t)n + 4);
    WideCharToMultiByte(CP_UTF8, 0, s.p, -1, utf, n, NULL, NULL);
    h = CreateFileW(g_reportPath, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        static const BYTE bom[3] = { 0xEF, 0xBB, 0xBF };
        WriteFile(h, bom, 3, &wr, NULL);
        WriteFile(h, utf, (DWORD)(n - 1), &wr, NULL);
        CloseHandle(h);
    } else {
        g_reportPath[0] = 0;
    }
    MFree(utf); MFree(s.p);
}

/* ------------------------------------------------------------------ worker */
void E_FolderName(const WCHAR *customer, WCHAR *out, int cap)
{
    SYSTEMTIME st; WCHAR c[80]; int i, o = 0;
    GetLocalTime(&st);
    wsprintfW(out, L"%04d%02d%02d", st.wYear, st.wMonth, st.wDay);
    if (customer && customer[0]) {
        for (i = 0; customer[i] && o < 40; i++) {
            WCHAR ch = customer[i];
            if (ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' || ch == L'?' || ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|' || ch < 32)
                ch = L'-';
            if (ch == L' ') ch = L'_';
            if (o == 0 && ch == L'_') continue;
            c[o++] = ch;
        }
        while (o > 0 && (c[o - 1] == L'_' || c[o - 1] == L'.' || c[o - 1] == L'-')) o--;
        c[o] = 0;
        if (o > 0) { WCat(out, L"_", cap); WCat(out, c, cap); }
    }
}

static void OpenLog(const WCHAR *name)
{
    WCopy(g_logPath, g_outDir, MAX_PATH);   WCatPath(g_logPath, name, MAX_PATH);
    hLog = CreateFileW(g_logPath, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hLog != INVALID_HANDLE_VALUE) {
        DWORD wr;
        if (GetFileSize(hLog, NULL) == 0) { static const BYTE bom[3] = { 0xEF, 0xBB, 0xBF }; WriteFile(hLog, bom, 3, &wr, NULL); }
        SetFilePointer(hLog, 0, NULL, FILE_END);
    } else g_logPath[0] = 0;
}

static int MakeOutDir(void)
{
    WCHAR name[128], full[MAX_PATH], alt[MAX_PATH]; int n;
    E_FolderName(P.customer, name, 128);
    WCopy(full, P.destRoot, MAX_PATH); WCatPath(full, name, MAX_PATH);
    if (IsDir(full) && !P.incremental) {
        for (n = 2; n < 100; n++) {
            WCHAR suf[16];
            wsprintfW(suf, L"_%d", n);
            WCopy(alt, full, MAX_PATH); WCat(alt, suf, MAX_PATH);
            if (!IsDir(alt)) { lstrcpyW(full, alt); break; }
        }
    }
    if (!IsDir(full)) {
        WCHAR *tmp = (WCHAR *)MAlloc(sizeof(WCHAR) * PATHMAX);
        int ok;
        lstrcpyW(tmp, full);
        ok = EnsureDir(tmp);
        MFree(tmp);
        if (!ok) return 0;
    }
    lstrcpyW(g_outDir, full);
    return 1;
}

static void FinishState(int st)
{
    gState = st;
    PostMessageW(g_notify, WM_ENG_DONE, (WPARAM)st, 0);
}

static void LogHeader(void)
{
    WCHAR b[600], t[40];
    Logf(0, L"==== Jon Bunch Computer Repair - Portable Data Backup Utility v" APP_VER L" ====", NULL);
    Logf(0, P.restore ? L"Mode: RESTORE" : (P.scanOnly ? L"Mode: SCAN ONLY (nothing will be copied)" : L"Mode: BACKUP"), NULL);
    if (P.cTicket[0]) Logf(0, L"Ticket: ", P.cTicket);
    if (P.cName[0])   Logf(0, L"Customer: ", P.cName);
    if (P.cDevice[0]) Logf(0, L"Device: ", P.cDevice);
    if (P.cTech[0])   Logf(0, L"Technician: ", P.cTech);
    if (!P.restore) {
        if (P.srcMode == 1) Logf(0, L"Source: another drive / offline Windows: ", P.srcPath);
        else Logf(0, L"Source: this computer", NULL);
    }
    wsprintfW(b, L"Computer: %s    User: %s    Administrator: %s", g_compName, g_userName, g_elevated ? L"yes" : L"no");
    Logf(0, b, NULL);
    Logf(0, L"Windows: ", g_osName);
    StampStr(&tStart, t);
    Logf(0, L"Started: ", t);
    wsprintfW(b, L"Options: verify=%s  incremental=%s  skip-junk=%s  skip-cloud-only=%s  all-profiles=%s",
              P.verify ? L"on" : L"off", P.incremental ? L"on" : L"off", P.skipJunk ? L"on" : L"off",
              P.skipCloud ? L"on" : L"off", P.allProfiles ? L"on" : L"off");
    Logf(0, b, NULL);
    Logf(0, L"This computer will not go to sleep while the job runs.", NULL);
}

static void SetPhase(const WCHAR *t)
{
    EnterCriticalSection(&cs);
    lstrcpynW(gPhase, t, 120);
    LeaveCriticalSection(&cs);
}

/* finish with an error: log it, write the report (unless scan-only) and tell the window */
static void Fail(const WCHAR *userMsg, const WCHAR *logLine)
{
    lstrcpynW(gMsg, userMsg, 300);
    Logf(2, logLine ? logLine : userMsg, NULL);
    GetLocalTime(&tEnd); tickEnd = GetTickCount();
    if (!P.scanOnly) WriteReport(ST_ERROR);
    FinishState(ST_ERROR);
}

/* write-speed test of the destination drive (24 MB, flushed to the device) for the time estimate */
static u64 MeasureWriteSpeed(const WCHAR *dir)
{
    WCHAR f[MAX_PATH]; HANDLE h; DWORD t0, el, wr; int i; u64 total = 0; ULARGE_INTEGER fa, tot, tf;
    if (!ioBuf || !GetDiskFreeSpaceExW(dir, &fa, &tot, &tf) || fa.QuadPart < (64ULL << 20)) return 0;
    lstrcpyW(f, dir); WCatPath(f, L"~jb_speedtest.tmp", MAX_PATH);
    h = CreateFileW(f, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    for (i = 0; i < BUFSZ; i += 4) *(DWORD *)(ioBuf + i) = (DWORD)i * 2654435761UL;
    t0 = GetTickCount();
    for (i = 0; i < 24 && !gCancel; i++) {
        if (!WriteFile(h, ioBuf, BUFSZ, &wr, NULL) || wr != BUFSZ) break;
        total += wr;
    }
    FlushFileBuffers(h);
    el = GetTickCount() - t0;
    CloseHandle(h); DeleteFileW(f);
    if (total == 0) return 0;
    if (el < 20) el = 20;
    return MulDivU64(total, 1000, el);
}

/* BitLocker check on the drive being read. Returns 0 if the job must stop. */
static int BitLockerStep(void)
{
    WCHAR drive[4], msg[400], prof[MAX_PATH]; int lvl;
    if (P.srcMode == 1) DriveOf(P.srcPath, drive);
    else { if (!SpecialFolder(0x28, prof)) prof[0] = 0; DriveOf(prof, drive); }
    if (!drive[0]) return 1;
    SetPhase(L"Checking drive encryption (BitLocker)...");
    lvl = Snap_CheckBL(drive, msg, 400, &gCancel);
    SetPhase(L"");
    if (lvl == 2) { AddAlert(msg); lstrcpynW(gMsg, msg, 300); Logf(2, msg, NULL); return 0; }
    if (lvl == 1) { if (!P.snapshot) AddAlert(msg); Logf(1, msg, NULL); }   /* with a snapshot, its own BitLocker alert says the same */
    else Logf(lvl == 0 ? 0 : 1, msg, NULL);
    return 1;
}

static DWORD WINAPI WorkerMain(LPVOID arg)
{
    int i, finalState, copyCancelled;
    WCHAR b[400], f1[40], f2[40];
    (void)arg;

    ioBuf = (BYTE *)VirtualAlloc(NULL, BUFSZ, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    scrA = (WCHAR *)MAlloc(sizeof(WCHAR) * (PATHMAX + 16));
    scrB = (WCHAR *)MAlloc(sizeof(WCHAR) * (PATHMAX + 16));
    scrC = (WCHAR *)MAlloc(sizeof(WCHAR) * (PATHMAX + 16));
    jobs = (Job *)MAlloc(sizeof(Job) * MAXJOBS);
    errBuf = (WCHAR *)MAlloc(sizeof(WCHAR) * (ERRBUF_CAP + 8));
    nJobs = 0;
    if (!ioBuf || !scrA || !scrB || !scrC || !jobs || !errBuf) {
        lstrcpyW(gMsg, L"Out of memory.");
        FinishState(ST_ERROR);
        return 1;
    }

    GetLocalTime(&tStart);
    tickStart = GetTickCount();

    /* output folder */
    g_reportPath[0] = 0; g_logPath[0] = 0;
    if (P.scanOnly) {
        P.incremental = 0;
        lstrcpyW(g_outDir, P.destRoot);
    } else if (!P.restore) {
        if (!MakeOutDir()) {
            WCHAR e[300];
            ErrText(GetLastError(), e, 300);
            wsprintfW(gMsg, L"The backup folder could not be created in:\n%s\n\n%s", P.destRoot, e);
            FinishState(ST_ERROR);
            return 1;
        }
    } else {
        lstrcpyW(g_outDir, P.restoreSrc);
    }
    {   /* FAT detection for the destination volume */
        WCHAR root[MAX_PATH], fs[32];
        const WCHAR *probe = P.restore ? (P.restoreDst[0] ? P.restoreDst : NULL) : g_outDir;
        g_fat32 = 0;
        if (probe && GetVolumePathNameW(probe, root, MAX_PATH) && GetVolumeInformationW(root, NULL, 0, NULL, NULL, NULL, fs, 32))
            g_fat32 = WEqI(fs, L"FAT32") || WEqI(fs, L"FAT");
    }
    if (!P.scanOnly) {
        OpenLog(P.restore ? L"Restore_Log.txt" : L"Backup_Log.txt");
        WCopy(g_reportPath, g_outDir, MAX_PATH);
        WCatPath(g_reportPath, P.restore ? L"Restore_Report.html" : L"Backup_Report.html", MAX_PATH);
    }
    LogHeader();
    if (g_fat32) Logf(1, L"Destination is FAT32: single files over 4 GB cannot be stored there.", NULL);
    /* backup/restore rights are only switched on when a run really needs them (other users' folders or an offline drive) */
    if (g_elevated && (P.allProfiles || P.srcMode == 1 || P.restore)) { EnablePriv(SE_BACKUP_NAME); EnablePriv(SE_RESTORE_NAME); }
    if (!g_elevated && (P.allProfiles || P.srcMode == 1)) Logf(1, L"Not running as administrator - other users' folders may be unreadable.", NULL);

    /* where are we reading from? */
    if (!P.restore && P.srcMode == 1) {
        E_DetectSource(P.srcPath, &gSrc);
        if (gSrc.kind == 0) {
            Fail(L"No Windows user folders were found at the chosen location.\n\nPick the drive (for example D:\\), its Users folder, or one user's folder.", L"No Windows user folders were found at the chosen source.");
            goto cleanup;
        }
        wsprintfW(b, L"Source has %d user profile(s).", gSrc.n);
        Logf(0, b, NULL);
    }
    if (!P.restore && P.checkBL) {
        if (!BitLockerStep()) {
            GetLocalTime(&tEnd); tickEnd = GetTickCount();
            if (!P.scanOnly) WriteReport(ST_ERROR);
            FinishState(ST_ERROR);
            goto cleanup;
        }
        if (gCancel) {
            GetLocalTime(&tEnd); tickEnd = GetTickCount();
            if (!P.scanOnly) WriteReport(ST_CANCEL);
            FinishState(ST_CANCEL); goto cleanup;
        }
    }

    /* build job list */
    if (P.restore) BuildRestoreJobs(); else BuildBackupJobs(g_outDir);
    if (nJobs == 0 && (P.restore || P.scanOnly || !P.snapshot)) {
        Fail(P.restore ? L"The selected backup does not contain any folders that can be restored."
                       : (P.srcMode == 1 ? L"None of the selected folders were found in the chosen user profiles."
                                         : L"None of the selected folders were found on this computer."), NULL);
        goto cleanup;
    }

    /* pass 1: scan */
    gState = ST_SCAN;
    Logf(0, L"Scanning folders...", NULL);
    for (i = 0; i < nJobs && !gCancel; i++) {
        WCHAR *s = (WCHAR *)MAlloc(sizeof(WCHAR) * PATHMAX), *d = (WCHAR *)MAlloc(sizeof(WCHAR) * PATHMAX);
        lstrcpyW(s, jobs[i].src); lstrcpyW(d, jobs[i].dst);
        SetCur(s);
        Walk(&jobs[i], s, d, 0, 0);
        MFree(s); MFree(d);
    }
    if (!gCancel) {
        FmtComma(scanFiles, f1); FmtSize(scanBytes, f2);
        wsprintfW(b, L"Found %s files, %s in total.", f1, f2);
        Logf(0, b, NULL);
    }
    if (P.scanOnly) {
        if (gCancel) { FinishState(ST_CANCEL); goto cleanup; }
        SetPhase(L"Measuring the speed of the destination drive...");
        gSpeed = MeasureWriteSpeed(P.destRoot);
        SetPhase(L"");
        GetLocalTime(&tEnd); tickEnd = GetTickCount();
        FinishState(ST_SCANDONE);
        goto cleanup;
    }
    if (!gCancel && !P.restore) {   /* free space check */
        ULARGE_INTEGER freeAvail, tot, tf;
        if (GetDiskFreeSpaceExW(g_outDir, &freeAvail, &tot, &tf)) {
            u64 fa = freeAvail.QuadPart;
            if (needBytes + (8ULL << 20) > fa) {
                WCHAR msg[300];
                FmtSize(needBytes, f1); FmtSize(fa, f2);
                wsprintfW(msg, L"Not enough free space on the destination drive.\n\nNeeded: %s\nAvailable: %s\n\nSelect fewer folders, turn on \"Skip files already backed up\" or use a larger drive.", f1, f2);
                Fail(msg, L"Not enough free space on the destination drive.");
                goto cleanup;
            }
        }
    }

    /* pass 2: copy */
    EnterCriticalSection(&cs);
    unitsTotal = scanBytes * (P.verify ? 2 : 1);
    LeaveCriticalSection(&cs);
    gState = ST_COPY;
    for (i = 0; i < nJobs && !gCancel; i++) {
        WCHAR *s = (WCHAR *)MAlloc(sizeof(WCHAR) * PATHMAX), *d = (WCHAR *)MAlloc(sizeof(WCHAR) * PATHMAX);
        lstrcpyW(s, jobs[i].src); lstrcpyW(d, jobs[i].dst);
        wsprintfW(b, L"%s: %s", P.restore ? L"Restoring" : L"Copying", jobs[i].label);
        Logf(0, b, NULL);
        Walk(&jobs[i], s, d, 1, 0);
        MFree(s); MFree(d);
    }
    copyCancelled = gCancel ? 1 : 0;

    /* system snapshot (after the data is safe) */
    if (!copyCancelled && !P.restore && P.snapshot) {
        WCHAR drive[4];
        gState = ST_SCAN;                       /* keeps Pause/Cancel available in the window */
        SetPhase(L"Collecting system information (this can take a minute)...");
        Logf(0, L"Collecting system snapshot...", NULL);
        Crumb(L"collecting system snapshot");
        if (P.srcMode == 1) { DriveOf(P.srcPath, drive); g_snap = Snap_Collect(1, &gSrc, drive, &gCancel, &g_snapOk); }
        else g_snap = Snap_Collect(0, NULL, L"", &gCancel, &g_snapOk);
        SetPhase(L"");
        if (gCancel) { Logf(1, L"System snapshot was cancelled.", NULL); MFree(g_snap); g_snap = NULL; gCancel = 0; }
        else if (!g_snapOk && P.srcMode == 0) Logf(1, L"Windows management (WMI) could not be used, so only basic system information was collected.", NULL);
        else Logf(0, L"System snapshot collected.", NULL);
    }

    GetLocalTime(&tEnd); tickEnd = GetTickCount();
    if (gMsg[0] && copyCancelled) finalState = ST_ERROR;
    else finalState = copyCancelled ? ST_CANCEL : ST_DONE;

    FmtComma(okFiles, f1);
    wsprintfW(b, L"%s %s: %s files OK, %u skipped, %u failed.", P.restore ? L"Restore" : L"Backup",
              finalState == ST_CANCEL ? L"cancelled" : (finalState == ST_ERROR ? L"stopped" : L"finished"),
              f1, (unsigned)skipFiles, (unsigned)failFiles);
    Logf(finalState == ST_DONE && failFiles == 0 ? 0 : 1, b, NULL);
    WriteReport(finalState);
    FinishState(finalState);

cleanup:
    if (hLog != INVALID_HANDLE_VALUE) { CloseHandle(hLog); hLog = INVALID_HANDLE_VALUE; }
    return 0;
}

static DWORD WINAPI Worker(LPVOID arg)
{
    DWORD r;
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);   /* no sleeping while a job runs */
    r = WorkerMain(arg);
    SetThreadExecutionState(ES_CONTINUOUS);
    return r;
}

/* ------------------------------------------------------------------ public API */
int E_IsRunning(void)
{
    return hThread && WaitForSingleObject(hThread, 0) == WAIT_TIMEOUT;
}

void E_Wait(void)
{
    if (hThread) WaitForSingleObject(hThread, 8000);
}

int E_Start(const EngParams *p)
{
    DWORD tid;
    if (E_IsRunning()) return -1;
    if (hThread) { CloseHandle(hThread); hThread = NULL; }
    if (ioBuf)  { VirtualFree(ioBuf, 0, MEM_RELEASE); ioBuf = NULL; }
    MFree(scrA); MFree(scrB); MFree(scrC); MFree(jobs); MFree(errBuf);
    scrA = scrB = scrC = NULL; jobs = NULL; errBuf = NULL; nJobs = 0;

    P = *p;
    EnterCriticalSection(&cs);
    scanFiles = scanBytes = needBytes = 0;
    doneFiles = copiedBytes = unitsDone = unitsTotal = 0;
    okFiles = skipFiles = failFiles = cloudSkip = junkSkip = folderErrs = 0;
    verOk = verBad = 0;
    curFile[0] = 0; gMsg[0] = 0; gPhase[0] = 0;
    MFree(g_snap); g_snap = NULL; g_snapOk = 0;
    MFree(gAlerts.p); gAlerts.p = NULL; gAlerts.len = gAlerts.cap = 0;
    nBig = 0; gSpeed = 0;
    ZeroMemory(&gSrc, sizeof(gSrc));
    logqLen = 0; logq[0] = 0;
    errLen = 0; errCount = 0; infoCount = 0;
    LeaveCriticalSection(&cs);
    gCancel = 0; gPaused = 0; gVerifying = 0;
    SetEvent(hRun);
    gState = ST_SCAN;
    hThread = CreateThread(NULL, 8 * 1024 * 1024, Worker, NULL, 0, &tid);
    if (!hThread) { gState = ST_IDLE; return -2; }
    return 0;
}

void E_Cancel(void)
{
    gCancel = 1;
    SetEvent(hRun);
}

void E_SetPause(int paused)
{
    gPaused = paused;
    if (paused) ResetEvent(hRun); else SetEvent(hRun);
}

void E_Snapshot(EngSnap *s)
{
    EnterCriticalSection(&cs);
    s->state = (int)gState; s->paused = (int)gPaused; s->verifying = (int)gVerifying; s->restore = P.restore;
    s->scanFiles = scanFiles; s->scanBytes = scanBytes;
    s->totFiles = scanFiles; s->totBytes = scanBytes;
    s->doneFiles = doneFiles; s->copiedBytes = copiedBytes;
    s->unitsDone = unitsDone; s->unitsTotal = unitsTotal;
    s->okFiles = okFiles; s->skipFiles = skipFiles; s->failFiles = failFiles;
    lstrcpynW(s->cur, curFile, 1024);
    lstrcpynW(s->msg, gMsg, 300);
    lstrcpynW(s->phase, gPhase, 120);
    LeaveCriticalSection(&cs);
}

void E_ScanSummary(ScanSummary *o)
{
    ULARGE_INTEGER fa, tot, tf;
    ZeroMemory(o, sizeof(*o));
    o->files = scanFiles; o->bytes = scanBytes; o->needBytes = needBytes;
    o->junk = junkSkip; o->cloud = cloudSkip; o->errs = folderErrs; o->speed = gSpeed;
    o->nRows = nJobs; o->nBig = nBig;
    if (P.destRoot[0] && GetDiskFreeSpaceExW(P.destRoot, &fa, &tot, &tf)) { o->haveFree = 1; o->freeBytes = fa.QuadPart; }
}

void E_ScanRow(int i, WCHAR *label, int cap, u64 *files, u64 *bytes)
{
    label[0] = 0; *files = 0; *bytes = 0;
    if (i < 0 || i >= nJobs || !jobs) return;
    lstrcpynW(label, jobs[i].label, cap); *files = jobs[i].sFiles; *bytes = jobs[i].sBytes;
}

void E_ScanBig(int i, WCHAR *label, int cap, u64 *files, u64 *bytes)
{
    label[0] = 0; *files = 0; *bytes = 0;
    if (i < 0 || i >= nBig) return;
    lstrcpynW(label, big[i].label, cap); *files = big[i].files; *bytes = big[i].bytes;
}

/* ------------------------------------------------------------------ init */
static int IsElevated(void)
{
    HANDLE t; TOKEN_ELEVATION e; DWORD sz; int r = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) {
        if (GetTokenInformation(t, TokenElevation, &e, sizeof(e), &sz)) r = e.TokenIsElevated != 0;
        CloseHandle(t);
    }
    return r;
}

static void EnablePriv(const WCHAR *name)
{
    HANDLE t; TOKEN_PRIVILEGES tp;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &t)) return;
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    if (LookupPrivilegeValueW(NULL, name, &tp.Privileges[0].Luid))
        AdjustTokenPrivileges(t, FALSE, &tp, 0, NULL, NULL);
    CloseHandle(t);
}

static void RegStr(HKEY k, const WCHAR *name, WCHAR *out, int cap)
{
    DWORD type = 0, sz = (DWORD)(cap * sizeof(WCHAR));
    out[0] = 0;
    if (RegQueryValueExW(k, name, NULL, &type, (LPBYTE)out, &sz) != ERROR_SUCCESS || type != REG_SZ) out[0] = 0;
}

void E_Init(void)
{
    DWORD n; HKEY k;
    InitializeCriticalSection(&cs);
    hRun = CreateEventW(NULL, TRUE, TRUE, NULL);
    CrcInit();
    g_elevated = IsElevated();
    n = 64; if (!GetComputerNameW(g_compName, &n)) lstrcpyW(g_compName, L"(unknown)");
    n = 64; if (!GetUserNameW(g_userName, &n)) lstrcpyW(g_userName, L"(unknown)");
    lstrcpyW(g_osName, L"Windows");
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0, KEY_READ | 0x100 /*KEY_WOW64_64KEY*/, &k) == ERROR_SUCCESS) {
        WCHAR prod[100], build[24], ver[24]; int bn = 0, i;
        RegStr(k, L"ProductName", prod, 100);
        RegStr(k, L"CurrentBuildNumber", build, 24);
        if (!build[0]) RegStr(k, L"CurrentBuild", build, 24);
        RegStr(k, L"DisplayVersion", ver, 24);
        RegCloseKey(k);
        for (i = 0; build[i] >= L'0' && build[i] <= L'9'; i++) bn = bn * 10 + (build[i] - L'0');
        if (prod[0]) {
            if (bn >= 22000 && WStartsI(prod, L"Windows 10")) { lstrcpyW(g_osName, L"Windows 11"); WCat(g_osName, prod + 10, 160); }
            else lstrcpynW(g_osName, prod, 160);
        }
        if (build[0]) {
            WCat(g_osName, L" (build ", 160);
            WCat(g_osName, build, 160);
            if (ver[0]) { WCat(g_osName, L", ", 160); WCat(g_osName, ver, 160); }
            WCat(g_osName, L")", 160);
        }
    }
}
