// MonsterHouseRecomp.exe: the one program there is to start. The first time it asks for the
// user's disc image and builds the game out of it, with the tools it carries (a zip at its own
// end, from tools/make_release.py); after that it starts the game.
//
//   MonsterHouseRecomp.exe [image]                               a window if there is a need for one
//   MonsterHouseRecomp.exe --prepare [--game=<image>] [--data=<folder>]   builds, without a window:
//       "progress <0 to 1> <what>" lines, and 0 when it worked
//   MonsterHouseRecomp.exe --play [--data=<folder>]              starts the game that was built
//
// Everything it writes goes in one folder, `data` beside it if not said: the game built, the
// disc image, the saves, settings.txt and monsterhouse.log.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "miniz/miniz.h"
#include "version.h"   // from tools/make_release.py

#define PATH 2048
#define TITLE L"Monster House Recomp"

static wchar_t g_self[PATH], g_data[PATH];
static HANDLE g_job;                         // what this starts, which ends when this does
static void (*g_report)(double, const char*);  // progress, or below zero a line of anything else
static char g_last[4096];                    // the last lines that were not progress

static void say(const char* fmt, ...) {
    char line[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    const size_t have = strlen(g_last), add = strlen(line);
    if (have + add + 3 > sizeof(g_last)) memmove(g_last, g_last + have / 2, have - have / 2 + 1);
    strcat(g_last, line);
    strcat(g_last, "\r\n");
    if (g_report) g_report(-1, line);
}
static void progress(double at, const char* what) { if (g_report) g_report(at, what); }

static void join(wchar_t* out, const wchar_t* a, const wchar_t* b) { _snwprintf(out, PATH, L"%ls\\%ls", a, b); out[PATH - 1] = 0; }
static bool exists(const wchar_t* p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }
static void utf8(const wchar_t* w, char* out, int size) { if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, size, 0, 0)) out[0] = 0; }
static void wide(const char* s, wchar_t* out, int size) { if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, out, size)) out[0] = 0; }
static void make_folders(const wchar_t* path) {
    wchar_t p[PATH];
    wcsncpy(p, path, PATH - 1);
    p[PATH - 1] = 0;
    for (wchar_t* s = p; *s; s++)
        if ((*s == L'\\' || *s == L'/') && s > p && s[-1] != L':') { const wchar_t was = *s; *s = 0; CreateDirectoryW(p, 0); *s = was; }
    CreateDirectoryW(p, 0);
}
static void remove_folder(const wchar_t* path) {
    wchar_t p[PATH];
    WIN32_FIND_DATAW f;
    join(p, path, L"*");
    HANDLE h = FindFirstFileW(p, &f);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..")) continue;
            join(p, path, f.cFileName);
            if ((f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) remove_folder(p);
            else { SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL); if (!DeleteFileW(p)) RemoveDirectoryW(p); }
        } while (FindNextFileW(h, &f));
        FindClose(h);
    }
    RemoveDirectoryW(path);
}
static bool file_is(const wchar_t* path, const char* text) {
    FILE* f = _wfopen(path, L"rb");
    if (!f) return false;
    char b[64] = "";
    b[fread(b, 1, sizeof(b) - 1, f)] = 0;
    fclose(f);
    return !strcmp(b, text);
}
// The disc image kept with the game. False if there is none.
static bool kept_image(wchar_t* out) {
    join(out, g_data, L"rom\\monsterhouse.iso");
    if (exists(out)) return true;
    join(out, g_data, L"rom\\monsterhouse.ciso");
    return exists(out);
}
static bool built(void) {
    wchar_t p[PATH], exe[PATH], rom[PATH];
    join(p, g_data, L"game\\version.txt");
    join(exe, g_data, L"game\\monsterhouse.exe");
    return file_is(p, VERSION) && exists(exe) && kept_image(rom);
}

// Whether it is the right disc, before anything slow. The reason if not.
static const char* wrong_image(const wchar_t* path) {
    static char why[256];
    unsigned char h[8] = {0};
    FILE* f = _wfopen(path, L"rb");
    if (!f) return "That file could not be opened.";
    size_t n = fread(h, 1, 8, f);
    if (n == 8 && !memcmp(h, "CISO", 4)) { fseek(f, 0x8000, SEEK_SET); n = fread(h, 1, 8, f); }
    fclose(f);
    if (!memcmp(h, "RVZ", 3) || !memcmp(h, "WIA", 3) || (h[0] == 0x01 && h[1] == 0xC0 && h[2] == 0x0B && h[3] == 0xB1))
        return "This image is compressed. In Dolphin, right-click the game, choose \"Convert File...\" and make it an ISO.";
    if (n == 8 && !memcmp(h, "GK5E78", 6)) return 0;
    if (n == 8 && !memcmp(h, "GK5", 3)) return "This is Monster House from another region. The US version (GK5E78) is needed.";
    snprintf(why, sizeof(why), "This is not a disc image of Monster House for the GameCube. The US version (GK5E78) is needed, as .iso or .ciso.");
    return why;
}

// ---- The tools ----
static bool unpack_tools(const wchar_t* to) {
    wchar_t p[PATH];
    join(p, to, L"version.txt");
    if (file_is(p, VERSION)) return true;
    remove_folder(to);
    make_folders(to);
    FILE* f = _wfopen(g_self, L"rb");
    char mark[8];
    unsigned long long size = 0;
    if (!f) { say("The program could not read itself."); return false; }
    _fseeki64(f, -16, SEEK_END);
    const long long end = _ftelli64(f);
    if (fread(&size, 8, 1, f) != 1 || fread(mark, 8, 1, f) != 1 || memcmp(mark, "MHRTOOLS", 8) || (long long)size > end) {
        fclose(f);
        say("This download is not complete. Please download it again.");
        return false;
    }
    _fseeki64(f, end - (long long)size, SEEK_SET);
    mz_zip_archive z;
    memset(&z, 0, sizeof(z));
    bool ok = mz_zip_reader_init_cfile(&z, f, size, 0);
    const mz_uint n = ok ? mz_zip_reader_get_num_files(&z) : 0;
    for (mz_uint i = 0; ok && i < n; i++) {
        mz_zip_archive_file_stat st;
        wchar_t name[PATH], folder[PATH];
        ok = mz_zip_reader_file_stat(&z, i, &st);
        if (!ok || st.m_is_directory) continue;
        wide(st.m_filename, name, PATH);
        for (wchar_t* s = name; *s; s++) if (*s == L'/') *s = L'\\';
        if (wcsstr(name, L"..") || wcschr(name, L':')) { ok = false; break; }
        join(p, to, name);
        wcscpy(folder, p);
        *wcsrchr(folder, L'\\') = 0;
        static wchar_t last[PATH];
        if (wcscmp(folder, last)) { make_folders(folder); wcscpy(last, folder); }
        FILE* o = _wfopen(p, L"wb");
        ok = o && mz_zip_reader_extract_to_cfile(&z, i, o, 0);
        if (o && fclose(o)) ok = false;
        if (i % 100 == 0) progress(0.01 + 0.08 * i / n, "Getting ready");
    }
    mz_zip_reader_end(&z);
    fclose(f);
    if (!ok) { say("The tools could not be unpacked to:\n%ls\nIs the disk full, or the folder read-only?", to); return false; }
    join(p, to, L"version.txt");
    FILE* v = _wfopen(p, L"wb");
    if (!v) return false;
    fputs(VERSION, v);
    fclose(v);
    return true;
}

static bool start(wchar_t* command, const wchar_t* folder, HANDLE out, PROCESS_INFORMATION* pi) {
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = out;
    if (!CreateProcessW(0, command, 0, 0, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, 0, folder, &si, pi)) return false;
    if (g_job) AssignProcessToJobObject(g_job, pi->hProcess);
    ResumeThread(pi->hThread);
    CloseHandle(pi->hThread);
    return true;
}

// 0 when the game is built and ready.
static int prepare(const wchar_t* image) {
    wchar_t tools[PATH], build[PATH], kept[PATH];
    g_last[0] = 0;
    progress(0.01, "Checking your copy");
    if (built()) { progress(1, "Already built"); return 0; }
    if (!image || !*image) {
        if (!kept_image(kept)) { say("No disc image was given."); return 1; }
        image = kept;
    }
    const char* why = wrong_image(image);
    if (why) { say("wrong-input game %s", why); return 2; }
    make_folders(g_data);
    join(build, g_data, L"build");
    join(tools, build, L"tools");
    if (!unpack_tools(tools)) return 1;

    static wchar_t cmd[PATH * 5];
    _snwprintf(cmd, PATH * 5, L"\"%ls\\python\\python.exe\" -E -s \"%ls\\app\\build.py\" \"--game=%ls\" \"--data=%ls\" --version=%hs",
               tools, tools, image, g_data, VERSION);
    SECURITY_ATTRIBUTES sa = {sizeof(sa), 0, TRUE};
    HANDLE r, w;
    PROCESS_INFORMATION pi;
    if (!CreatePipe(&r, &w, &sa, 0)) return 1;
    SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
    const bool ok = start(cmd, build, w, &pi);
    CloseHandle(w);
    if (!ok) { CloseHandle(r); say("Windows did not let the build start (error %lu). An antivirus program may have stopped it.", GetLastError()); return 1; }
    char line[2048];
    size_t n = 0;
    char c;
    DWORD got;
    while (ReadFile(r, &c, 1, &got, 0) && got) {
        if (c == '\r') continue;
        if (c != '\n' && n < sizeof(line) - 1) { line[n++] = c; continue; }
        line[n] = 0;
        n = 0;
        double at;
        int skip = 0;
        if (sscanf(line, "progress %lf %n", &at, &skip) == 1 && skip) progress(at, line + skip);
        else if (*line) say("%s", line);
    }
    CloseHandle(r);
    DWORD code = 1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    if (code) return code < 126 ? (int)code : 1;
    if (!built()) { say("The build ended, but the game is not there."); return 1; }
    progress(0.98, "Cleaning up");
    remove_folder(build);
    progress(1, "Ready");
    return 0;
}

static int play(void) {
    wchar_t exe[PATH + 16], log[PATH];
    _snwprintf(exe, PATH + 16, L"\"%ls\\game\\monsterhouse.exe\"", g_data);
    join(log, g_data, L"monsterhouse.log");
    SECURITY_ATTRIBUTES sa = {sizeof(sa), 0, TRUE};
    HANDLE out = CreateFileW(log, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    PROCESS_INFORMATION pi;
    if (!start(exe, g_data, out, &pi)) { CloseHandle(out); return -1; }
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(out);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    // The game may have started itself again, as the console's reset does.
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION a;
    while (g_job && QueryInformationJobObject(g_job, JobObjectBasicAccountingInformation, &a, sizeof(a), 0) && a.ActiveProcesses) Sleep(300);
    return code < 126 ? (int)code : 1;
}

// ---- Without a window ----
static HANDLE g_out;
static void to_output(double at, const char* what) {
    char line[2300];
    if (at < 0) snprintf(line, sizeof(line), "%s\n", what);
    else snprintf(line, sizeof(line), "progress %.3f %s\n", at, what);
    DWORD n;
    if (g_out && g_out != INVALID_HANDLE_VALUE) WriteFile(g_out, line, (DWORD)strlen(line), &n, 0);
}

// ---- The window ----
enum { kChoose = 100, kDone = WM_APP, kProgress };
static HWND g_win, g_text, g_bar, g_button, g_note;
static HFONT g_font, g_big;
static HBRUSH g_back;
static int g_dpi = 96;
static volatile LONG g_busy;
static bool g_ready;
static wchar_t g_image[PATH];
static int px(int v) { return MulDiv(v, g_dpi, 96); }

static void to_window(double at, const char* what) {
    if (at < 0) return;
    char* copy = _strdup(what);
    PostMessageW(g_win, kProgress, (WPARAM)(at * 1000), (LPARAM)copy);
}
static DWORD WINAPI worker(void* p) {
    (void)p;
    PostMessageW(g_win, kDone, (WPARAM)prepare(g_image[0] ? g_image : 0), 0);
    return 0;
}
static void begin(void) {
    if (InterlockedExchange(&g_busy, 1)) return;
    EnableWindow(g_button, FALSE);
    ShowWindow(g_bar, SW_SHOW);
    SendMessageW(g_bar, PBM_SETPOS, 0, 0);
    SetWindowTextW(g_note, L"This takes 2 to 15 minutes, once. You can use the computer meanwhile; if you close this window, it goes on from here next time.");
    CloseHandle(CreateThread(0, 0, worker, 0, 0, 0));
}
static void choose(void) {
    OPENFILENAMEW o;
    memset(&o, 0, sizeof(o));
    g_image[0] = 0;
    o.lStructSize = sizeof(o);
    o.hwndOwner = g_win;
    o.lpstrFilter = L"GameCube disc images (*.iso; *.ciso)\0*.iso;*.ciso;*.gcm\0All files\0*.*\0";
    o.lpstrFile = g_image;
    o.nMaxFile = PATH;
    o.lpstrTitle = L"Your Monster House disc image";
    o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&o)) begin();
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_COMMAND:
        if (LOWORD(wp) == kChoose) { if (g_ready) DestroyWindow(w); else choose(); }
        return 0;
    case WM_DROPFILES:
        if (!g_busy && !g_ready && DragQueryFileW((HDROP)wp, 0, g_image, PATH)) begin();
        DragFinish((HDROP)wp);
        return 0;
    case kProgress: {
        wchar_t t[512];
        wide((char*)lp, t, 512);
        SetWindowTextW(g_text, t);
        SendMessageW(g_bar, PBM_SETPOS, wp, 0);
        free((void*)lp);
        return 0;
    }
    case kDone:
        g_busy = 0;
        EnableWindow(g_button, TRUE);
        SetFocus(g_button);
        if (wp == 0) {
            g_ready = true;
            SetWindowTextW(g_text, L"The game is ready.");
            SetWindowTextW(g_note, L"From now on, starting this program starts the game. The folder \"data\" beside it has the game in it, so please keep that to yourself.");
            SetWindowTextW(g_button, L"Play");
            FlashWindow(w, TRUE);
        } else {
            wchar_t t[4200];
            const char* why = strstr(g_last, "wrong-input game ");
            wide(why ? why + 17 : g_last, t, 4200);
            ShowWindow(g_bar, SW_HIDE);
            SetWindowTextW(g_text, L"Choose your Monster House disc image to set the game up.");
            SetWindowTextW(g_note, L"You can also drag the file onto this window.");
            MessageBoxW(w, *t ? t : L"It stopped, and did not say why.", TITLE, MB_OK | MB_ICONWARNING);
        }
        return 0;
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        SetTextColor((HDC)wp, (HWND)lp == g_note ? RGB(0xB9, 0xB3, 0xC6) : RGB(0xF4, 0xEF, 0xE2));
        return (LRESULT)g_back;
    case WM_CLOSE:
        g_ready = false;   // closed, and not by Play
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}
static HWND child(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int cx, int cy, HFONT font, int id) {
    HWND h = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(cx), px(cy), g_win, (HMENU)(INT_PTR)id, GetModuleHandleW(0), 0);
    if (font) SendMessageW(h, WM_SETFONT, (WPARAM)font, TRUE);
    return h;
}
// True when the user pressed Play.
static bool window(void) {
    INITCOMMONCONTROLSEX ic = {sizeof(ic), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&ic);
    HDC dc = GetDC(0);
    g_dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(0, dc);
    g_back = CreateSolidBrush(RGB(0x17, 0x12, 0x1F));
    WNDCLASSW c;
    memset(&c, 0, sizeof(c));
    c.lpfnWndProc = proc;
    c.hInstance = GetModuleHandleW(0);
    c.lpszClassName = L"MonsterHouseRecompSetup";
    c.hbrBackground = g_back;
    c.hCursor = LoadCursorW(0, (LPCWSTR)IDC_ARROW);
    c.hIcon = LoadIconW(c.hInstance, MAKEINTRESOURCEW(1));
    RegisterClassW(&c);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT r = {0, 0, px(520), px(268)};
    AdjustWindowRect(&r, style, FALSE);
    const int cx = r.right - r.left, cy = r.bottom - r.top;
    g_win = CreateWindowExW(WS_EX_ACCEPTFILES, c.lpszClassName, TITLE, style, (GetSystemMetrics(SM_CXSCREEN) - cx) / 2,
                            (GetSystemMetrics(SM_CYSCREEN) - cy) / 2, cx, cy, 0, 0, c.hInstance, 0);
    g_font = CreateFontW(-px(15), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_big = CreateFontW(-px(26), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    child(L"STATIC", TITLE, SS_NOPREFIX, 28, 20, 464, 38, g_big, 0);
    g_text = child(L"STATIC", L"Choose your Monster House disc image to set the game up.", SS_NOPREFIX, 28, 68, 464, 24, g_font, 0);
    g_bar = child(PROGRESS_CLASSW, L"", PBS_SMOOTH, 28, 98, 464, 16, 0, 0);
    SendMessageW(g_bar, PBM_SETRANGE32, 0, 1000);
    ShowWindow(g_bar, SW_HIDE);
    g_note = child(L"STATIC", L"It has to be the US GameCube version, as .iso or .ciso. You can also drag the file onto this window.", SS_NOPREFIX, 28, 124, 464, 62, g_font, 0);
    g_button = child(L"BUTTON", L"Choose disc image...", BS_DEFPUSHBUTTON | WS_TABSTOP, 28, 204, 200, 40, g_font, kChoose);
    ShowWindow(g_win, SW_SHOW);
    SetFocus(g_button);
    g_report = to_window;
    wchar_t kept[PATH];
    if (g_image[0] || kept_image(kept)) begin();   // named already, or a newer version of what was built
    MSG m;
    while (GetMessageW(&m, 0, 0, 0) > 0) {
        if (IsDialogMessageW(g_win, &m)) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return g_ready;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, wchar_t* line, int show) {
    (void)inst; (void)prev; (void)line; (void)show;
    GetModuleFileNameW(0, g_self, PATH);
    g_job = CreateJobObjectW(0, 0);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li;
    memset(&li, 0, sizeof(li));
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (g_job) SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &li, sizeof(li));

    int n = 0, mode = 0;
    wchar_t** a = CommandLineToArgvW(GetCommandLineW(), &n);
    for (int i = 1; i < n; i++) {
        const bool two = i + 1 < n;
        if (!wcscmp(a[i], L"--prepare")) mode = 1;
        else if (!wcscmp(a[i], L"--play")) mode = 2;
        else if (!wcsncmp(a[i], L"--game=", 7)) wcsncpy(g_image, a[i] + 7, PATH - 1);
        else if (!wcsncmp(a[i], L"--data=", 7)) wcsncpy(g_data, a[i] + 7, PATH - 1);
        else if (!wcscmp(a[i], L"--game") && two) wcsncpy(g_image, a[++i], PATH - 1);
        else if (!wcscmp(a[i], L"--data") && two) wcsncpy(g_data, a[++i], PATH - 1);
        else if (a[i][0] != L'-') wcsncpy(g_image, a[i], PATH - 1);
    }
    if (!g_data[0]) {
        if (!GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", g_data, PATH)) {
            wcscpy(g_data, g_self);
            wcscpy(wcsrchr(g_data, L'\\') + 1, L"data");
        }
    }
    wchar_t full[PATH];
    if (GetFullPathNameW(g_data, PATH, full, 0)) wcscpy(g_data, full);
    if (g_image[0] && GetFullPathNameW(g_image, PATH, full, 0)) wcscpy(g_image, full);
    for (size_t e = wcslen(g_data); e > 3 && g_data[e - 1] == L'\\';) g_data[--e] = 0;

    if (mode == 1) {
        g_out = GetStdHandle(STD_OUTPUT_HANDLE);
        g_report = to_output;
        return prepare(g_image[0] ? g_image : 0);
    }
    if (!built() && mode != 2) {
        if (!window()) return 0;
        ShowWindow(g_win, SW_HIDE);
    }
    const int code = play();
    if (code >= 0) return code;
    MessageBoxW(0, L"The game could not be started. If an antivirus program removed it, allow it there, delete the folder \"data\\game\" and start this again.", TITLE, MB_OK | MB_ICONERROR);
    return 1;
}
