/* Jon Bunch Computer Repair - system snapshot and BitLocker check (native Windows management calls).
   Snapshot data is passed around as text lines:  JB|TAG|field|field|...   (one per line, '\n' separated) */
#define COBJMACROS
#include "jb.h"
#include <objbase.h>
#include <oleauto.h>
#include <wbemcli.h>

#define KEY_W64 0x0100

/* ------------------------------------------------------------------ small helpers */
static int ToInt(const WCHAR *s)
{
    int v = 0;
    while (*s == L' ') s++;
    while (*s >= L'0' && *s <= L'9') v = v * 10 + (*s++ - L'0');
    return v;
}

static void Fld(SB *o, const WCHAR *v)
{
    for (; *v; v++) SBC(o, (*v == L'|' || *v == L'\r' || *v == L'\n') ? L' ' : *v);
}

static void Line(SB *o, const WCHAR *tag, const WCHAR *a, const WCHAR *b, const WCHAR *c, const WCHAR *d, const WCHAR *e, const WCHAR *f, const WCHAR *g)
{
    const WCHAR *v[7]; int i;
    v[0] = a; v[1] = b; v[2] = c; v[3] = d; v[4] = e; v[5] = f; v[6] = g;
    SBA(o, L"JB|"); SBA(o, tag);
    for (i = 0; i < 7 && v[i]; i++) { SBC(o, L'|'); Fld(o, v[i]); }
    SBC(o, L'\n');
}
#define L2(o, t, a, b) Line(o, t, a, b, 0, 0, 0, 0, 0)

static int RegS(HKEY k, const WCHAR *name, WCHAR *out, int cap)
{
    DWORD t = 0, sz = (DWORD)((cap - 1) * sizeof(WCHAR));
    out[0] = 0;
    if (RegQueryValueExW(k, name, NULL, &t, (LPBYTE)out, &sz) != ERROR_SUCCESS || (t != REG_SZ && t != REG_EXPAND_SZ)) { out[0] = 0; return 0; }
    out[sz / sizeof(WCHAR) < (DWORD)cap ? sz / sizeof(WCHAR) : (DWORD)cap - 1] = 0;
    return out[0] != 0;
}

static int RegD(HKEY k, const WCHAR *name, DWORD *v)
{
    DWORD t = 0, sz = 4;
    if (RegQueryValueExW(k, name, NULL, &t, (LPBYTE)v, &sz) != ERROR_SUCCESS || t != REG_DWORD) return 0;
    return 1;
}

static void FmtGB(u64 bytes, WCHAR *out)
{
    u64 tenths = bytes / 107374182ULL;       /* 1 GB / 10 */
    wsprintfW(out, L"%u.%u", (unsigned)(tenths / 10), (unsigned)(tenths % 10));
}

/* ------------------------------------------------------------------ Windows management (WMI, native COM - no helper programs) */
static const GUID kClsLocator = { 0x4590f811, 0x1d3a, 0x11d0, { 0x89, 0x1f, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24 } };
static const GUID kIidLocator = { 0xdc12a687, 0x737f, 0x11cf, { 0x88, 0x4d, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24 } };

/* property helpers: everything is read as text, numbers parsed from it */
static void PStr(IWbemClassObject *o, const WCHAR *name, WCHAR *out, int cap)
{
    VARIANT v; out[0] = 0;
    VariantInit(&v);
    if (SUCCEEDED(IWbemClassObject_Get(o, name, 0, &v, NULL, NULL))) {
        if (V_VT(&v) == VT_BSTR && V_BSTR(&v)) lstrcpynW(out, V_BSTR(&v), cap);
        else if (V_VT(&v) != VT_NULL && V_VT(&v) != VT_EMPTY && V_VT(&v) != VT_BOOL && !(V_VT(&v) & VT_ARRAY)) {
            if (SUCCEEDED(VariantChangeType(&v, &v, 0, VT_BSTR)) && V_BSTR(&v)) lstrcpynW(out, V_BSTR(&v), cap);
        }
    }
    VariantClear(&v);
}

static int PBool(IWbemClassObject *o, const WCHAR *name)
{
    VARIANT v; int r = 0;
    VariantInit(&v);
    if (SUCCEEDED(IWbemClassObject_Get(o, name, 0, &v, NULL, NULL)) && V_VT(&v) == VT_BOOL) r = V_BOOL(&v) ? 1 : 0;
    VariantClear(&v);
    return r;
}

static u64 PU64(IWbemClassObject *o, const WCHAR *name)
{
    WCHAR b[40]; u64 v = 0; const WCHAR *c;
    PStr(o, name, b, 40);
    for (c = b; *c >= L'0' && *c <= L'9'; c++) v = v * 10 + (u64)(*c - L'0');
    return v;
}

static void WmiDate(const WCHAR *w, int withTime, WCHAR *out)      /* 20240105123456.000000+000 */
{
    int i; out[0] = 0;
    if (lstrlenW(w) < 12) return;
    for (i = 0; i < 12; i++) if (w[i] < L'0' || w[i] > L'9') return;
    if (withTime) wsprintfW(out, L"%.4s-%.2s-%.2s %.2s:%.2s", w, w + 4, w + 6, w + 8, w + 10);
    else wsprintfW(out, L"%.4s-%.2s-%.2s", w, w + 4, w + 6);
}

typedef void (*RowFn)(IWbemClassObject *o, SB *out, void *ctx);

static IWbemServices *WmiConnect(IWbemLocator *loc, const WCHAR *ns)
{
    IWbemServices *svc = NULL; BSTR b = SysAllocString(ns);
    HRESULT hr;
    if (!b) return NULL;
    hr = IWbemLocator_ConnectServer(loc, b, NULL, NULL, NULL, 0, NULL, NULL, &svc);
    SysFreeString(b);
    if (FAILED(hr)) return NULL;
    CoSetProxyBlanket((IUnknown *)svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
    return svc;
}

/* returns number of rows, or -1 if the query was refused / the class does not exist */
static int WmiQuery(IWbemServices *svc, const WCHAR *wql, RowFn fn, SB *out, void *ctx, int maxRows)
{
    IEnumWbemClassObject *en = NULL; BSTR l = SysAllocString(L"WQL"), q = SysAllocString(wql);
    HRESULT hr; int n = 0;
    if (!l || !q) { SysFreeString(l); SysFreeString(q); return -1; }
    hr = IWbemServices_ExecQuery(svc, l, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, NULL, &en);
    SysFreeString(l); SysFreeString(q);
    if (FAILED(hr) || !en) return -1;
    CoSetProxyBlanket((IUnknown *)en, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
    while (n < maxRows) {
        IWbemClassObject *obj = NULL; ULONG ret = 0;
        hr = IEnumWbemClassObject_Next(en, 15000, 1, &obj, &ret);
        if (FAILED(hr) || ret == 0 || !obj) { if (FAILED(hr) && n == 0) n = -1; break; }
        if (fn) fn(obj, out, ctx);
        IWbemClassObject_Release(obj);
        n++;
    }
    IEnumWbemClassObject_Release(en);
    return n;
}

/* runs an instance method that has no inputs, returns the output-parameters object (or NULL) */
static IWbemClassObject *WmiMethod(IWbemServices *svc, const WCHAR *path, const WCHAR *method)
{
    IWbemClassObject *outp = NULL; BSTR p = SysAllocString(path), m = SysAllocString(method);
    HRESULT hr = E_FAIL;
    if (p && m) hr = IWbemServices_ExecMethod(svc, p, m, 0, NULL, NULL, &outp, NULL);
    SysFreeString(p); SysFreeString(m);
    return SUCCEEDED(hr) ? outp : NULL;
}

/* ---- row handlers: each writes JB| lines */
static void RowCS(IWbemClassObject *o, SB *out, void *ctx)
{
    WCHAR b[300], g[40]; u64 mem;
    PStr(o, L"Name", b, 300); if (b[0]) L2(out, L"SYS", L"Computer name", b);
    PStr(o, L"Manufacturer", b, 300); if (b[0]) L2(out, L"SYS", L"Manufacturer", b);
    PStr(o, L"Model", b, 300); if (b[0]) L2(out, L"SYS", L"Model", b);
    mem = PU64(o, L"TotalPhysicalMemory");
    if (mem) { FmtGB(mem, g); lstrcatW(g, L" GB"); L2(out, L"SYS", L"Memory (RAM)", g); }
    (void)ctx;
}
static void RowBios(IWbemClassObject *o, SB *out, void *ctx)
{
    WCHAR b[300], v[200], m[100];
    PStr(o, L"SerialNumber", b, 300); if (b[0]) L2(out, L"SYS", L"Serial number (BIOS)", b);
    PStr(o, L"SMBIOSBIOSVersion", v, 200); PStr(o, L"Manufacturer", m, 100);
    if (v[0]) { lstrcatW(v, L" ("); lstrcatW(v, m); lstrcatW(v, L")"); L2(out, L"SYS", L"BIOS version", v); }
    (void)ctx;
}
static void RowCPU(IWbemClassObject *o, SB *out, void *ctx)
{
    WCHAR b[300], c[40], t[40], x[100];
    PStr(o, L"Name", b, 300); if (b[0]) L2(out, L"SYS", L"Processor", b);
    PStr(o, L"NumberOfCores", c, 40); PStr(o, L"NumberOfLogicalProcessors", t, 40);
    if (c[0] && t[0]) { lstrcpyW(x, c); lstrcatW(x, L" / "); lstrcatW(x, t); L2(out, L"SYS", L"Cores / threads", x); }
    (void)ctx;
}
static void RowOS(IWbemClassObject *o, SB *out, void *ctx)
{
    WCHAR cap[200], bn[40], b[300], d[60], w[80];
    PStr(o, L"Caption", cap, 200); PStr(o, L"BuildNumber", bn, 40);
    lstrcpyW(b, cap); if (bn[0]) { lstrcatW(b, L" (build "); lstrcatW(b, bn); lstrcatW(b, L")"); }
    if (b[0]) L2(out, L"SYS", L"Operating system", b);
    PStr(o, L"OSArchitecture", b, 300); if (b[0]) L2(out, L"SYS", L"Architecture", b);
    PStr(o, L"InstallDate", w, 80); WmiDate(w, 0, d); if (d[0]) L2(out, L"SYS", L"Windows installed", d);
    PStr(o, L"LastBootUpTime", w, 80); WmiDate(w, 1, d); if (d[0]) L2(out, L"SYS", L"Last boot", d);
    PStr(o, L"RegisteredUser", b, 300); if (b[0]) L2(out, L"SYS", L"Registered owner", b);
    (void)ctx;
}
static void RowGPU(IWbemClassObject *o, SB *out, void *ctx)
{
    WCHAR b[200]; PStr(o, L"Name", b, 200);
    if (b[0]) { WCHAR *acc = (WCHAR *)ctx; if (acc[0]) lstrcatW(acc, L", "); if (lstrlenW(acc) + lstrlenW(b) < 900) lstrcatW(acc, b); }
    (void)out;
}
static void RowDisk(IWbemClassObject *o, SB *out, void *ctx)
{
    WCHAR m[200], g[40], itf[60], mt[100], st[60], sn[100]; u64 sz = PU64(o, L"Size");
    PStr(o, L"Model", m, 200); PStr(o, L"InterfaceType", itf, 60); PStr(o, L"MediaType", mt, 100);
    PStr(o, L"Status", st, 60); PStr(o, L"SerialNumber", sn, 100);
    g[0] = 0; if (sz) FmtGB(sz, g);
    Line(out, L"DISK", m, g, itf, mt, st, sn, 0);
    (void)ctx;
}
static void RowSmart(IWbemClassObject *o, SB *out, void *ctx)
{
    WCHAR n[300]; PStr(o, L"InstanceName", n, 300);
    L2(out, L"SMART", n, PBool(o, L"PredictFailure") ? L"FAILURE PREDICTED" : L"OK");
    (void)ctx;
}
static void RowBat(IWbemClassObject *o, SB *out, void *ctx)
{
    WCHAR n[200], pc[40], st[40], code[20]; int c;
    PStr(o, L"Name", n, 200); PStr(o, L"EstimatedChargeRemaining", pc, 40); lstrcatW(pc, L"%");
    PStr(o, L"BatteryStatus", code, 20); c = ToInt(code);
    lstrcpyW(st, c == 1 ? L"Discharging" : c == 2 ? L"On AC power" : c == 3 ? L"Fully charged" : c == 4 ? L"Low" : c == 5 ? L"Critical" : c == 6 ? L"Charging" : L"Unknown");
    Line(out, L"BAT", n, pc, st, 0, 0, 0, 0);
    (void)ctx;
}
static void RowDesign(IWbemClassObject *o, SB *out, void *ctx) { *(u64 *)ctx = PU64(o, L"DesignedCapacity"); (void)out; }
static void RowFull(IWbemClassObject *o, SB *out, void *ctx) { *(u64 *)ctx = PU64(o, L"FullChargedCapacity"); (void)out; }
static void RowAV(IWbemClassObject *o, SB *out, void *ctx)
{
    WCHAR n[200], ps[40]; unsigned s, on; const WCHAR *state, *sig;
    PStr(o, L"displayName", n, 200); PStr(o, L"productState", ps, 40);
    s = (unsigned)ToInt(ps); on = (s >> 12) & 15;
    state = on == 1 ? L"On" : on == 0 ? L"Off" : on == 2 ? L"Snoozed" : on == 3 ? L"Expired" : L"Unknown";
    sig = (s & 240) == 16 ? L"Out of date" : L"Up to date";
    Line(out, L"AV", n, state, sig, 0, 0, 0, 0);
    (void)ctx;
}
static void RowStart(IWbemClassObject *o, SB *out, void *ctx)
{
    WCHAR n[200], c[400], l[200];
    PStr(o, L"Name", n, 200); PStr(o, L"Command", c, 400); PStr(o, L"Location", l, 200);
    Line(out, L"START", n, c, l, 0, 0, 0, 0);
    (void)ctx;
}

typedef struct { IWbemServices *svc; WCHAR drive[8]; } BLCtx;
static void RowBL(IWbemClassObject *o, SB *out, void *ctx)
{
    BLCtx *bc = (BLCtx *)ctx; WCHAR dl[16], path[400], t[40], pct[40]; const WCHAR *p = L"Unknown", *l = L"", *c = L"";
    IWbemClassObject *r;
    PStr(o, L"DriveLetter", dl, 16);
    if (bc->drive[0] && lstrcmpiW(dl, bc->drive) != 0) return;
    PStr(o, L"__PATH", path, 400);
    pct[0] = 0;
    if (path[0]) {
        if ((r = WmiMethod(bc->svc, path, L"GetProtectionStatus")) != NULL) {
            PStr(r, L"ProtectionStatus", t, 40);
            if (t[0] == L'1') p = L"On"; else if (t[0] == L'0') p = L"Off";
            IWbemClassObject_Release(r);
        }
        if ((r = WmiMethod(bc->svc, path, L"GetLockStatus")) != NULL) {
            PStr(r, L"LockStatus", t, 40);
            if (t[0] == L'1') l = L"Locked"; else if (t[0] == L'0') l = L"Unlocked";
            IWbemClassObject_Release(r);
        }
        if ((r = WmiMethod(bc->svc, path, L"GetConversionStatus")) != NULL) {
            int cv;
            PStr(r, L"ConversionStatus", t, 40); PStr(r, L"EncryptionPercentage", pct, 40);
            cv = t[0] ? ToInt(t) : -1;
            c = cv == 0 ? L"Fully decrypted" : cv == 1 ? L"Fully encrypted" : cv == 2 ? L"Encryption in progress" : cv == 3 ? L"Decryption in progress" : cv == 4 ? L"Encryption paused" : cv == 5 ? L"Decryption paused" : L"";
            IWbemClassObject_Release(r);
        }
    }
    Line(out, L"BL", dl, p, l, c, pct, 0, 0);
}

typedef struct { int mode; WCHAR drive[8]; SB out; int ok; volatile LONG refs; HANDLE done; } WJob;

static void DoWmi(WJob *j)
{
    IWbemLocator *loc = NULL; IWbemServices *cim = NULL, *svc;
    SB *o = &j->out; int n;
    if (FAILED(CoCreateInstance(&kClsLocator, NULL, CLSCTX_INPROC_SERVER, &kIidLocator, (void **)&loc)) || !loc) return;
    if (j->mode != 2) {
        cim = WmiConnect(loc, L"ROOT\\CIMV2");
        if (!cim) { IWbemLocator_Release(loc); return; }
        j->ok = 1;
        if (j->mode == 0) {
            WCHAR gpu[1000]; gpu[0] = 0;
            WmiQuery(cim, L"SELECT Name, Manufacturer, Model, TotalPhysicalMemory FROM Win32_ComputerSystem", RowCS, o, NULL, 1);
            WmiQuery(cim, L"SELECT SerialNumber, SMBIOSBIOSVersion, Manufacturer FROM Win32_BIOS", RowBios, o, NULL, 1);
            WmiQuery(cim, L"SELECT Name, NumberOfCores, NumberOfLogicalProcessors FROM Win32_Processor", RowCPU, o, NULL, 1);
            WmiQuery(cim, L"SELECT Caption, BuildNumber, OSArchitecture, InstallDate, LastBootUpTime, RegisteredUser FROM Win32_OperatingSystem", RowOS, o, NULL, 1);
            WmiQuery(cim, L"SELECT Name FROM Win32_VideoController", RowGPU, o, gpu, 8);
            if (gpu[0]) L2(o, L"SYS", L"Graphics", gpu);
        }
        WmiQuery(cim, L"SELECT Model, Size, InterfaceType, MediaType, Status, SerialNumber FROM Win32_DiskDrive", RowDisk, o, NULL, 32);
        svc = WmiConnect(loc, L"ROOT\\WMI");
        if (svc) { WmiQuery(svc, L"SELECT InstanceName, PredictFailure FROM MSStorageDriver_FailurePredictStatus", RowSmart, o, NULL, 32); IWbemServices_Release(svc); }
    }
    /* BitLocker */
    {
        BLCtx bc; WCHAR er[200];
        svc = WmiConnect(loc, L"ROOT\\CIMV2\\Security\\MicrosoftVolumeEncryption");
        lstrcpyW(bc.drive, j->drive);
        bc.svc = svc;
        if (!svc) L2(o, L"BLNA", L"BitLocker management is not available on this Windows (or administrator rights are missing).", NULL);
        else {
            n = WmiQuery(svc, L"SELECT * FROM Win32_EncryptableVolume", RowBL, o, &bc, 64);
            if (n < 0) { lstrcpyW(er, L"BitLocker information was refused (administrator rights are needed)."); L2(o, L"BLNA", er, NULL); }
            IWbemServices_Release(svc);
        }
    }
    if (j->mode == 0 && cim) {
        u64 dc = 0, fc = 0;
        WmiQuery(cim, L"SELECT Name, EstimatedChargeRemaining, BatteryStatus FROM Win32_Battery", RowBat, o, NULL, 4);
        svc = WmiConnect(loc, L"ROOT\\WMI");
        if (svc) {
            WmiQuery(svc, L"SELECT DesignedCapacity FROM BatteryStaticData", RowDesign, o, &dc, 1);
            WmiQuery(svc, L"SELECT FullChargedCapacity FROM BatteryFullChargedCapacity", RowFull, o, &fc, 1);
            IWbemServices_Release(svc);
            if (dc > 0 && fc > 0) {
                WCHAR a[30], b[30], c[30];
                wsprintfW(a, L"%u", (unsigned)dc); wsprintfW(b, L"%u", (unsigned)fc); wsprintfW(c, L"%u", (unsigned)MulDivU64(fc, 100, dc));
                Line(o, L"BATCAP", a, b, c, 0, 0, 0, 0);
            }
        }
        svc = WmiConnect(loc, L"ROOT\\SecurityCenter2");
        if (svc) { WmiQuery(svc, L"SELECT displayName, productState FROM AntiVirusProduct", RowAV, o, NULL, 16); IWbemServices_Release(svc); }
        WmiQuery(cim, L"SELECT Name, Command, Location FROM Win32_StartupCommand", RowStart, o, NULL, 40);
    }
    if (cim) IWbemServices_Release(cim);
    IWbemLocator_Release(loc);
}

static DWORD WINAPI WmiThread(LPVOID p)
{
    WJob *j = (WJob *)p; int inited;
    inited = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED));
    Crumb(L"wmi thread start");
    DoWmi(j);
    Crumb(L"wmi thread done");
    L2(&j->out, L"DONE", L"ok", NULL);
    if (inited) CoUninitialize();
    SetEvent(j->done);
    if (InterlockedDecrement(&j->refs) == 0) { CloseHandle(j->done); MFree(j->out.p); MFree(j); }
    return 0;
}

/* Collects JB| lines through WMI in a worker thread (so a hung WMI service cannot freeze the program).
   Returns 1 when WMI could be used. *lines is heap text (free with MFree). */
static int Wmi_Collect(int mode, const WCHAR *drive, volatile LONG *cancel, DWORD timeoutMs, WCHAR **lines)
{
    WJob *j = (WJob *)MAlloc(sizeof(WJob)); HANDLE th; DWORD t0; int ok = 0, fin = 0;
    *lines = NULL;
    if (!j) return 0;
    j->mode = mode; j->drive[0] = 0; if (drive) lstrcpynW(j->drive, drive, 8);
    j->out.p = NULL; j->out.len = j->out.cap = 0; j->ok = 0; j->refs = 2;
    j->done = CreateEventW(NULL, TRUE, FALSE, NULL);
    th = CreateThread(NULL, 0, WmiThread, j, 0, NULL);
    if (!th || !j->done) { if (th) CloseHandle(th); MFree(j); return 0; }
    CloseHandle(th);
    t0 = GetTickCount();
    for (;;) {
        if (WaitForSingleObject(j->done, 80) == WAIT_OBJECT_0) { fin = 1; break; }
        if ((cancel && *cancel) || GetTickCount() - t0 > timeoutMs) break;
    }
    if (fin) {
        *lines = j->out.p; j->out.p = NULL;       /* take the text; the thread no longer needs it */
        ok = j->ok;
    }
    if (InterlockedDecrement(&j->refs) == 0) { CloseHandle(j->done); MFree(j->out.p); MFree(j); }
    if (!*lines) *lines = (WCHAR *)MAlloc(sizeof(WCHAR));
    return ok;
}

/* ------------------------------------------------------------------ parsed records */
typedef struct { WCHAR *f[9]; int n; } Rec;
typedef struct { WCHAR *buf; Rec *r; int n; } Parsed;

static void ParseLines(const WCHAR *lines, Parsed *P)
{
    int nl = 0, cap, i; const WCHAR *c; WCHAR *w;
    P->buf = NULL; P->r = NULL; P->n = 0;
    if (!lines || !lines[0]) return;
    for (c = lines; *c; c++) if (*c == L'\n') nl++;
    cap = nl + 2;
    P->buf = (WCHAR *)MAlloc(((size_t)lstrlenW(lines) + 2) * sizeof(WCHAR));
    lstrcpyW(P->buf, lines);
    P->r = (Rec *)MAlloc(sizeof(Rec) * (size_t)cap);
    w = P->buf;
    while (*w && P->n < cap - 1) {
        Rec *r = &P->r[P->n];
        WCHAR *e = w; int k = 0;
        while (*e && *e != L'\n') e++;
        if (*e) *e++ = 0;
        if (w[0] == L'J' && w[1] == L'B' && w[2] == L'|') {
            WCHAR *q = w + 3;
            r->f[k++] = q;
            while (*q && k < 9) {
                if (*q == L'|') { *q = 0; r->f[k++] = q + 1; }
                q++;
            }
            r->n = k;
            for (i = k; i < 9; i++) r->f[i] = L"";
            P->n++;
        }
        w = e;
    }
}

static void FreeParsed(Parsed *P) { MFree(P->buf); MFree(P->r); P->buf = NULL; P->r = NULL; P->n = 0; }

static int CountTag(const Parsed *P, const WCHAR *tag)
{
    int i, c = 0;
    for (i = 0; i < P->n; i++) if (lstrcmpW(P->r[i].f[0], tag) == 0) c++;
    return c;
}

/* ------------------------------------------------------------------ native information (plain Windows calls) */
static void NativeVols(SB *o)
{
    WCHAR t[64], u[64], v[64]; DWORD drives; int i;
    drives = GetLogicalDrives();
    for (i = 0; i < 26; i++) {
        WCHAR root[4]; UINT dt; ULARGE_INTEGER fa, tot, tf;
        if (!(drives & (1u << i))) continue;
        root[0] = (WCHAR)(L'A' + i); root[1] = L':'; root[2] = L'\\'; root[3] = 0;
        dt = GetDriveTypeW(root);
        if (dt != DRIVE_FIXED && dt != DRIVE_REMOVABLE) continue;
        if (!GetDiskFreeSpaceExW(root, &fa, &tot, &tf) || tot.QuadPart == 0) continue;
        {
            WCHAR label[64], fs[32], dl[4];
            label[0] = 0; fs[0] = 0;
            GetVolumeInformationW(root, label, 64, NULL, NULL, NULL, fs, 32);
            dl[0] = root[0]; dl[1] = L':'; dl[2] = 0;
            FmtGB(tot.QuadPart, t); FmtGB(fa.QuadPart, u);
            wsprintfW(v, L"%u", (unsigned)MulDivU64(fa.QuadPart, 100, tot.QuadPart));
            Line(o, L"VOL", dl, label, fs, dt == DRIVE_FIXED ? L"Fixed" : L"Removable", t, u, v);
        }
    }
}

static void NativeBaseline(SB *o)
{
    WCHAR b[300], t[64]; HKEY k; SYSTEM_INFO si; MEMORYSTATUSEX ms;

    L2(o, L"SYS", L"Computer name", g_compName);
    L2(o, L"SYS", L"Operating system", g_osName);
    GetNativeSystemInfo(&si);
    L2(o, L"SYS", L"Architecture", si.wProcessorArchitecture == 9 ? L"64-bit (x64)" : (si.wProcessorArchitecture == 12 ? L"64-bit (ARM)" : L"32-bit (x86)"));
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ | KEY_W64, &k) == ERROR_SUCCESS) {
        if (RegS(k, L"ProcessorNameString", b, 300)) L2(o, L"SYS", L"Processor", b);
        RegCloseKey(k);
    }
    wsprintfW(b, L"%u", (unsigned)si.dwNumberOfProcessors);
    L2(o, L"SYS", L"Logical processors", b);
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        FmtGB(ms.ullTotalPhys, t); lstrcpyW(b, t); lstrcatW(b, L" GB");
        L2(o, L"SYS", L"Memory (RAM)", b);
    }
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\BIOS", 0, KEY_READ | KEY_W64, &k) == ERROR_SUCCESS) {
        if (RegS(k, L"SystemManufacturer", b, 300)) L2(o, L"SYS", L"Manufacturer", b);
        if (RegS(k, L"SystemProductName", b, 300)) L2(o, L"SYS", L"Model", b);
        if (RegS(k, L"BIOSVersion", b, 300)) L2(o, L"SYS", L"BIOS version", b);
        RegCloseKey(k);
    }
    NativeVols(o);
    L2(o, L"NOTE", L"Windows management (WMI) was not available, so only basic information could be collected.", NULL);
}

/* ------------------------------------------------------------------ offline Windows (registry hives) */
static void RegSubStr(HKEY root, const WCHAR *path, const WCHAR *name, WCHAR *out, int cap)
{
    HKEY k; out[0] = 0;
    if (RegOpenKeyExW(root, path, 0, KEY_READ | KEY_W64, &k) == ERROR_SUCCESS) { RegS(k, name, out, cap); RegCloseKey(k); }
}

static int HasText(const WCHAR *hay, const WCHAR *needle)
{
    int nl = lstrlenW(needle); const WCHAR *h;
    if (!hay) return 0;
    for (h = hay; *h; h++) if (*h == needle[0] && CompareStringW(LOCALE_INVARIANT, 0, h, nl, needle, nl) == CSTR_EQUAL) return 1;
    return 0;
}

static void OfflineUninstall(SB *o, HKEY root, const WCHAR *hivePath, int *count)
{
    HKEY k; DWORD i;
    if (RegOpenKeyExW(root, hivePath, 0, KEY_READ | KEY_W64, &k) != ERROR_SUCCESS) return;
    for (i = 0; *count < 600; i++) {
        WCHAR name[260]; DWORD nl = 260; HKEY sk;
        if (RegEnumKeyExW(k, i, name, &nl, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        if (RegOpenKeyExW(k, name, 0, KEY_READ | KEY_W64, &sk) == ERROR_SUCCESS) {
            WCHAR dn[300], dv[100], pb[200]; DWORD sc = 0;
            RegS(sk, L"DisplayName", dn, 300);
            RegD(sk, L"SystemComponent", &sc);
            if (dn[0] && !sc) {
                WCHAR key[340]; wsprintfW(key, L"JB|SW|%s|", dn);
                if (HasText(o->p, key)) { RegCloseKey(sk); continue; }
                RegS(sk, L"DisplayVersion", dv, 100); RegS(sk, L"Publisher", pb, 200);
                Line(o, L"SW", dn, dv, pb, 0, 0, 0, 0);
                (*count)++;
            }
            RegCloseKey(sk);
        }
    }
    RegCloseKey(k);
}

static void OfflineRegistry(SB *o, const SrcInfo *si)
{
    WCHAR winDir[MAX_PATH], hive[MAX_PATH], b[300]; int i, k;
    WCHAR parent[MAX_PATH];
    LONG r1;

    lstrcpyW(parent, si->usersDir);
    k = lstrlenW(parent);
    while (k > 3 && parent[k - 1] == L'\\') parent[--k] = 0;
    for (k = lstrlenW(parent) - 1; k > 1; k--) if (parent[k] == L'\\') break;
    if (k == 2) parent[3] = 0;               /* X:\Users -> X:\ */
    else if (k > 2) parent[k] = 0;
    lstrcpyW(winDir, parent); WCatPath(winDir, L"Windows\\System32\\config", MAX_PATH);

    lstrcpyW(hive, winDir); WCatPath(hive, L"SOFTWARE", MAX_PATH);
    if (GetFileAttributesW(hive) == INVALID_FILE_ATTRIBUTES) {
        L2(o, L"NOTE", L"No Windows registry was found on this drive, so the operating system could not be identified.", NULL);
        return;
    }
    RegUnLoadKeyW(HKEY_LOCAL_MACHINE, L"JB_OFF_SW");
    r1 = RegLoadKeyW(HKEY_LOCAL_MACHINE, L"JB_OFF_SW", hive);
    if (r1 != ERROR_SUCCESS) {
        L2(o, L"NOTE", L"The offline Windows registry could not be opened (run this program as administrator to read it).", NULL);
    } else {
        WCHAR prod[160], build[24], ver[40], owner[100]; HKEY ck; int cnt = 0, bn = 0;
        prod[0] = build[0] = ver[0] = owner[0] = 0;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"JB_OFF_SW\\Microsoft\\Windows NT\\CurrentVersion", 0, KEY_READ | KEY_W64, &ck) == ERROR_SUCCESS) {
            DWORD inst = 0;
            RegS(ck, L"ProductName", prod, 160);
            RegS(ck, L"CurrentBuildNumber", build, 24); if (!build[0]) RegS(ck, L"CurrentBuild", build, 24);
            RegS(ck, L"DisplayVersion", ver, 40); if (!ver[0]) RegS(ck, L"ReleaseId", ver, 40);
            RegS(ck, L"RegisteredOwner", owner, 100);
            for (i = 0; build[i] >= L'0' && build[i] <= L'9'; i++) bn = bn * 10 + (build[i] - L'0');
            if (bn >= 22000 && WStartsI(prod, L"Windows 10")) { lstrcpyW(b, L"Windows 11"); lstrcatW(b, prod + 10); lstrcpyW(prod, b); }
            lstrcpyW(b, prod);
            if (build[0]) { lstrcatW(b, L" (build "); lstrcatW(b, build); if (ver[0]) { lstrcatW(b, L", "); lstrcatW(b, ver); } lstrcatW(b, L")"); }
            L2(o, L"SYS", L"Operating system (offline install)", b);
            if (owner[0]) L2(o, L"SYS", L"Registered owner", owner);
            if (RegD(ck, L"InstallDate", &inst) && inst) {
                u64 t = (u64)inst * 10000000ULL + 116444736000000000ULL; FILETIME ft; SYSTEMTIME st;
                ft.dwLowDateTime = (DWORD)(t & 0xFFFFFFFF); ft.dwHighDateTime = (DWORD)(t >> 32);
                if (FileTimeToSystemTime(&ft, &st)) { wsprintfW(b, L"%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay); L2(o, L"SYS", L"Windows installed", b); }
            }
            RegCloseKey(ck);
        }
        OfflineUninstall(o, HKEY_LOCAL_MACHINE, L"JB_OFF_SW\\Microsoft\\Windows\\CurrentVersion\\Uninstall", &cnt);
        OfflineUninstall(o, HKEY_LOCAL_MACHINE, L"JB_OFF_SW\\Wow6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", &cnt);
        RegUnLoadKeyW(HKEY_LOCAL_MACHINE, L"JB_OFF_SW");
    }

    lstrcpyW(hive, winDir); WCatPath(hive, L"SYSTEM", MAX_PATH);
    RegUnLoadKeyW(HKEY_LOCAL_MACHINE, L"JB_OFF_SYS");
    if (GetFileAttributesW(hive) != INVALID_FILE_ATTRIBUTES && RegLoadKeyW(HKEY_LOCAL_MACHINE, L"JB_OFF_SYS", hive) == ERROR_SUCCESS) {
        HKEY sk; DWORD cur = 1; WCHAR path[200], nm[100];
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"JB_OFF_SYS\\Select", 0, KEY_READ | KEY_W64, &sk) == ERROR_SUCCESS) { RegD(sk, L"Current", &cur); RegCloseKey(sk); }
        wsprintfW(path, L"JB_OFF_SYS\\ControlSet%03u\\Control\\ComputerName\\ComputerName", (unsigned)cur);
        RegSubStr(HKEY_LOCAL_MACHINE, path, L"ComputerName", nm, 100);
        if (nm[0]) L2(o, L"SYS", L"Computer name (offline install)", nm);
        RegUnLoadKeyW(HKEY_LOCAL_MACHINE, L"JB_OFF_SYS");
    }

    /* profiles and when they were last used */
    for (i = 0; i < si->n; i++) {
        WCHAR p[MAX_PATH], when[40]; WIN32_FILE_ATTRIBUTE_DATA a;
        lstrcpyW(p, si->kind == 2 ? si->single : si->usersDir);
        if (si->kind == 1) WCatPath(p, si->names[i], MAX_PATH);
        WCatPath(p, L"NTUSER.DAT", MAX_PATH);
        lstrcpyW(when, L"-");
        if (GetFileAttributesExW(p, GetFileExInfoStandard, &a)) {
            SYSTEMTIME st; FILETIME lf;
            if (FileTimeToLocalFileTime(&a.ftLastWriteTime, &lf) && FileTimeToSystemTime(&lf, &st))
                wsprintfW(when, L"%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
        }
        L2(o, L"PROF", si->names[i], when);
    }
}

/* ------------------------------------------------------------------ public: collect */
WCHAR *Snap_Collect(int offline, const SrcInfo *si, const WCHAR *drive, volatile LONG *cancel, int *psOk)
{
    SB o; WCHAR *lines = NULL; int ok;
    o.p = NULL; o.len = o.cap = 0;
    if (offline) OfflineRegistry(&o, si);
    ok = Wmi_Collect(offline ? 1 : 0, drive, cancel, 120000, &lines);
    if (psOk) *psOk = ok;
    if (!offline && !ok) {
        /* Windows management unavailable or failed: fall back to what plain Windows calls can tell us */
        MFree(o.p); o.p = NULL; o.len = o.cap = 0;
        NativeBaseline(&o);
    } else {
        if (lines && lines[0]) SBA(&o, lines);
        NativeVols(&o);
    }
    MFree(lines);
    if (!offline) {
        int cnt = 0;
        OfflineUninstall(&o, HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", &cnt);
        OfflineUninstall(&o, HKEY_LOCAL_MACHINE, L"SOFTWARE\\Wow6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", &cnt);
        OfflineUninstall(&o, HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", &cnt);
    }
    if (!o.p) o.p = (WCHAR *)MAlloc(sizeof(WCHAR));
    return o.p;
}

/* ------------------------------------------------------------------ public: BitLocker check */
int Snap_CheckBL(const WCHAR *drive, WCHAR *msg, int cap, volatile LONG *cancel)
{
    WCHAR *lines = NULL; Parsed P; int i, level = -1, ok;
    WCHAR d[8];
    lstrcpynW(d, drive, 3);
    msg[0] = 0;
    ok = Wmi_Collect(2, d, cancel, 45000, &lines);
    ParseLines(lines, &P);
    for (i = 0; i < P.n; i++) {
        Rec *r = &P.r[i];
        if (lstrcmpW(r->f[0], L"BL") == 0) {
            const WCHAR *prot = r->f[2], *lock = r->f[3], *conv = r->f[4];
            if (lstrcmpW(lock, L"Locked") == 0) {
                level = 2;
                wsprintfW(msg, L"Drive %s is BitLocker-LOCKED. Unlock it first (right-click the drive in File Explorer > Unlock Drive, or run: manage-bde -unlock %s -RecoveryPassword <48-digit key>), then try again.", d, d);
            } else if (lstrcmpW(prot, L"On") == 0 || lstrcmpW(conv, L"Fully encrypted") == 0 || WStartsI(conv, L"Encryption")) {
                level = 1;
                wsprintfW(msg, L"Drive %s uses BitLocker encryption (currently unlocked). Keep the customer's recovery key handy.", d);
            } else {
                level = 0;
                wsprintfW(msg, L"Drive %s is not BitLocker-encrypted.", d);
            }
        }
    }
    if (level < 0) {
        if (CountTag(&P, L"BLNA") == 0 && ok && lines && lines[0]) { level = 0; wsprintfW(msg, L"Drive %s: no BitLocker information (not encrypted or not supported).", d); }
        else lstrcpyW(msg, L"BitLocker status could not be checked (needs administrator rights and a Windows edition with BitLocker).");
    }
    FreeParsed(&P); MFree(lines);
    (void)cap;
    return level;
}

/* ------------------------------------------------------------------ rendering */
static void Cell(SB *s, const WCHAR *t) { SBA(s, L"<td>"); SBE(s, t); SBA(s, L"</td>"); }

static void Table(SB *s, const Parsed *P, const WCHAR *tag, const WCHAR *title, const WCHAR *cols)
{
    int i, nc = 1, c; const WCHAR *q;
    if (CountTag(P, tag) == 0) return;
    for (q = cols; *q; q++) if (*q == L';') nc++;
    SBA(s, L"<h3>"); SBA(s, title); SBA(s, L"</h3>\n<table class=\"grid\"><tr>");
    q = cols;
    for (c = 0; c < nc; c++) {
        SBA(s, L"<th>");
        while (*q && *q != L';') { SBC(s, *q); q++; }
        if (*q == L';') q++;
        SBA(s, L"</th>");
    }
    SBA(s, L"</tr>\n");
    for (i = 0; i < P->n; i++) {
        const Rec *r = &P->r[i];
        if (lstrcmpW(r->f[0], tag) != 0) continue;
        SBA(s, L"<tr>");
        for (c = 0; c < nc; c++) Cell(s, r->f[c + 1]);
        SBA(s, L"</tr>\n");
    }
    SBA(s, L"</table>\n");
}

void Snap_Render(SB *s, const WCHAR *lines)
{
    Parsed P; int i, nsw;
    ParseLines(lines, &P);
    if (P.n == 0) { SBA(s, L"<p class=\"note\">No system information was collected.</p>\n"); FreeParsed(&P); return; }

    if (CountTag(&P, L"SYS")) {
        SBA(s, L"<h3>Computer</h3>\n<table>\n");
        for (i = 0; i < P.n; i++) {
            if (lstrcmpW(P.r[i].f[0], L"SYS") != 0) continue;
            SBA(s, L"<tr><th>"); SBE(s, P.r[i].f[1]); SBA(s, L"</th><td>"); SBE(s, P.r[i].f[2]); SBA(s, L"</td></tr>\n");
        }
        SBA(s, L"</table>\n");
    }
    Table(s, &P, L"PROF", L"User profiles on this drive", L"Profile;Last used");
    Table(s, &P, L"DISK", L"Storage devices", L"Model;Size (GB);Interface;Type;Status;Serial");
    Table(s, &P, L"SMART", L"S.M.A.R.T. failure prediction", L"Drive;Result");
    Table(s, &P, L"VOL", L"Volumes", L"Drive;Label;File system;Type;Size (GB);Free (GB);Free %");
    Table(s, &P, L"BL", L"Drive encryption (BitLocker)", L"Drive;Protection;Lock;Status;Encrypted %");
    Table(s, &P, L"BAT", L"Battery", L"Battery;Charge;State");
    Table(s, &P, L"BATCAP", L"Battery capacity", L"Designed (mWh);Full charge now (mWh);Health %");
    Table(s, &P, L"AV", L"Antivirus (Windows Security Center)", L"Product;State;Signatures");
    Table(s, &P, L"START", L"Startup programs", L"Name;Command;Location");
    nsw = CountTag(&P, L"SW");
    if (nsw) {
        WCHAR n[20];
        wsprintfW(n, L"%d", nsw);
        SBA(s, L"<h3>Installed programs ("); SBA(s, n); SBA(s, L")</h3>\n<div class=\"cols\">\n");
        for (i = 0; i < P.n; i++) {
            if (lstrcmpW(P.r[i].f[0], L"SW") != 0) continue;
            SBA(s, L"<div>"); SBE(s, P.r[i].f[1]);
            if (P.r[i].f[2][0]) { SBA(s, L" <span>"); SBE(s, P.r[i].f[2]); SBA(s, L"</span>"); }
            SBA(s, L"</div>\n");
        }
        SBA(s, L"</div>\n");
    }
    for (i = 0; i < P.n; i++) {
        if (lstrcmpW(P.r[i].f[0], L"NOTE") == 0 || lstrcmpW(P.r[i].f[0], L"BLNA") == 0) {
            SBA(s, L"<p class=\"note\">"); SBE(s, P.r[i].f[1]); SBA(s, L"</p>\n");
        }
    }
    FreeParsed(&P);
}

static void Alert(SB *s, const WCHAR *a, const WCHAR *b, const WCHAR *c, const WCHAR *d)
{
    SBA(s, L"<li>"); SBE(s, a);
    if (b) SBE(s, b);
    if (c) SBE(s, c);
    if (d) SBE(s, d);
    SBA(s, L"</li>\n");
}

/* adds <li> items for anything the technician should notice; returns how many */
int Snap_Alerts(SB *s, const WCHAR *lines, int offline)
{
    Parsed P; int i, n = 0, sys = 0, av = 0, done = 0;
    ParseLines(lines, &P);
    for (i = 0; i < P.n; i++) {
        Rec *r = &P.r[i]; const WCHAR *t = r->f[0]; WCHAR num[32];
        if (lstrcmpW(t, L"SMART") == 0 && r->f[2][0] && lstrcmpW(r->f[2], L"OK") != 0) {
            Alert(s, L"A drive is reporting that it is about to FAIL (S.M.A.R.T.): ", r->f[1], L" - back up now and replace the drive.", NULL); n++;
        } else if (lstrcmpW(t, L"DISK") == 0 && r->f[5][0] && lstrcmpiW(r->f[5], L"OK") != 0) {
            Alert(s, L"Disk health status is \"", r->f[5], L"\" for the drive ", r->f[1]); n++;
        } else if (lstrcmpW(t, L"VOL") == 0 && lstrcmpW(r->f[4], L"Fixed") == 0 && r->f[7][0] && ToInt(r->f[7]) < 10) {
            wsprintfW(num, L"%d", ToInt(r->f[7])); lstrcatW(num, L"% free.");
            Alert(s, L"Drive ", r->f[1], L" is almost full - only ", num); n++;
        } else if (lstrcmpW(t, L"BL") == 0) {
            if (lstrcmpW(r->f[3], L"Locked") == 0) { Alert(s, L"Drive ", r->f[1], L" is BitLocker-LOCKED - it must be unlocked before its files can be read.", NULL); n++; }
            else if (lstrcmpW(r->f[2], L"On") == 0) { Alert(s, L"BitLocker is ON for drive ", r->f[1], L" - make sure the customer has the recovery key before any repair or reset.", NULL); n++; }
        } else if (lstrcmpW(t, L"BATCAP") == 0 && ToInt(r->f[3]) > 0 && ToInt(r->f[3]) < 60) {
            wsprintfW(num, L"%d", ToInt(r->f[3])); lstrcatW(num, L"% of its original capacity.");
            Alert(s, L"Battery is worn: it holds only ", num, NULL, NULL); n++;
        } else if (lstrcmpW(t, L"AV") == 0) {
            av++;
            if (lstrcmpW(r->f[2], L"On") != 0 && lstrcmpW(r->f[2], L"Unknown") != 0) { Alert(s, L"Antivirus \"", r->f[1], L"\" is not active.", NULL); n++; }
            else if (lstrcmpW(r->f[3], L"Out of date") == 0) { Alert(s, L"Antivirus \"", r->f[1], L"\" has out-of-date definitions.", NULL); n++; }
        } else if (lstrcmpW(t, L"SYS") == 0) sys++;
        else if (lstrcmpW(t, L"DONE") == 0) done++;
    }
    if (!offline && sys > 0 && done > 0 && av == 0) {
        Alert(s, L"No antivirus product is reported by Windows Security Center.", NULL, NULL, NULL); n++;
    }
    FreeParsed(&P);
    return n;
}
