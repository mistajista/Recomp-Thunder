/* launcher.c - asks for the ROMs (zip or folder) before the game starts.
 * Standard Windows controls with our own colours over a poster (launcher_art.png), laid out again for the screen's scaling (also when the window moves to another
 * screen). A gamepad works too: A or Start plays. Needs app.manifest linked in for sharp text. */
#include "launcher.h"
#include "menu.h"
#include "romset.h"
#include <SDL3/SDL.h>

#ifdef _WIN32
#define COBJMACROS
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <stdlib.h>

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif
enum { ID_ZIP = 101, ID_FOLDER, ID_SHOW, ID_PATH };
enum { CW = 680, CH = 372, M = 28 };                       /* inside of the window at 100% scaling */
static HWND win, title, sub, path_box, zip_b, folder_b, status, show_c, play_b, quit_b;
static HFONT f_big, f_text;
static HBRUSH panel, cream;
static SDL_Surface *poster;                                /* the backdrop, three times launcher size */
static HBITMAP back; static int back_w, back_h;            /* ... scaled for this window */
static HWND hot; static bool show_on;
#define DARK  RGB(23, 18, 20)
#define CREAM RGB(255, 248, 236)
static int dpi = 96; static bool ready, done, play, armed;
static const DWORD STYLE = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;

static void to_wide(const char *s, wchar_t *w, int n) { if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n)) w[0] = 0; }
static int px(int v) { return MulDiv(v, dpi, 96); }
static UINT window_dpi(HWND h) {                           /* Windows 10 and later; the whole system's scaling before that */
    typedef UINT (WINAPI *F)(HWND); F f = (F)(void *)GetProcAddress(GetModuleHandleW(L"user32"), "GetDpiForWindow");
    if (f && f(h)) return f(h);
    HDC dc = GetDC(NULL); UINT d = (UINT)GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(NULL, dc); return d;
}
static SIZE outer(void) {                                  /* window size around CW x CH, title bar included */
    typedef BOOL (WINAPI *F)(LPRECT, DWORD, BOOL, DWORD, UINT); F f = (F)(void *)GetProcAddress(GetModuleHandleW(L"user32"), "AdjustWindowRectExForDpi");
    RECT r = { 0, 0, px(CW), px(CH) };
    if (!f || !f(&r, STYLE, FALSE, 0, (UINT)dpi)) AdjustWindowRectEx(&r, STYLE, FALSE, 0);
    SIZE s = { r.right - r.left, r.bottom - r.top }; return s;
}
static HFONT font(int size, int weight) {
    return CreateFontW(-px(size), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
}
static void put(HWND h, int x, int y, int w, int hh, HFONT f) {
    SetWindowPos(h, NULL, px(x), px(y), px(w), px(hh), SWP_NOZORDER | SWP_NOACTIVATE); SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE);
}
static void layout(void) {
    HFONT a = f_big, b = f_text; f_big = font(30, FW_BOLD); f_text = font(14, FW_NORMAL);
    put(title, M, 18, 330, 44, f_big);
    put(sub, M, 66, 340, 42, f_text);
    put(path_box, M, 118, 330, 24, f_text);
    put(zip_b, M, 156, 130, 32, f_text); put(folder_b, M + 140, 156, 130, 32, f_text);
    put(status, M, 200, 322, 62, f_text);
    put(show_c, M, 266, 230, 26, f_text);
    put(play_b, M, 306, 140, 38, f_text); put(quit_b, M + 150, 306, 90, 38, f_text);
    if (a) DeleteObject(a);
    if (b) DeleteObject(b);
    if (back) { DeleteObject(back); back = NULL; }
    RedrawWindow(win, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}
static HBITMAP bitmap(HDC dc, int w, int h, void **bits) {
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0, 0, 0, 0 } } };
    return CreateDIBSection(dc, &bi, DIB_RGB_COLORS, bits, NULL, 0);
}
static void load_poster(void) {
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(2), (LPCWSTR)RT_RCDATA); HGLOBAL g = r ? LoadResource(NULL, r) : NULL;
    SDL_IOStream *io = g ? SDL_IOFromConstMem(LockResource(g), SizeofResource(NULL, r)) : NULL;
    SDL_Surface *s = io ? SDL_LoadPNG_IO(io, true) : NULL;
    if (s) { poster = SDL_ConvertSurface(s, SDL_PIXELFORMAT_XRGB8888); SDL_DestroySurface(s); }
}
static void paint_back(HDC dc) {                           /* the poster, averaged down to the window's size */
    RECT r; GetClientRect(win, &r); int w = r.right, h = r.bottom;
    if (!poster || w < 1 || h < 1) { FillRect(dc, &r, panel); return; }
    if (!back || back_w != w || back_h != h) {
        uint32_t *d; if (back) DeleteObject(back);
        if (!(back = bitmap(dc, w, h, (void **)&d))) { FillRect(dc, &r, panel); return; }
        back_w = w; back_h = h;
        for (int y = 0; y < h; y++) {
            int y0 = y * poster->h / h, y1 = (y + 1) * poster->h / h; if (y1 <= y0) y1 = y0 + 1;
            for (int x = 0; x < w; x++) {
                int x0 = x * poster->w / w, x1 = (x + 1) * poster->w / w, c[3] = { 0, 0, 0 }, n = 0; if (x1 <= x0) x1 = x0 + 1;
                for (int j = y0; j < y1; j++) {
                    const uint32_t *s = (const uint32_t *)((const uint8_t *)poster->pixels + j * poster->pitch);
                    for (int i = x0; i < x1; i++, n++) { c[0] += s[i] >> 16 & 255; c[1] += s[i] >> 8 & 255; c[2] += s[i] & 255; }
                }
                d[y * w + x] = (uint32_t)(c[0] / n) << 16 | (uint32_t)(c[1] / n) << 8 | (uint32_t)(c[2] / n);
            }
        }
    }
    HDC m = CreateCompatibleDC(dc); HGDIOBJ o = SelectObject(m, back); BitBlt(dc, 0, 0, w, h, m, 0, 0, SRCCOPY); SelectObject(m, o); DeleteDC(m);
}
static void box(HDC dc, int x, int y, int w, int h, int round, COLORREF fill, COLORREF edge, int thick) {   /* smooth rounded box: drawn 4x and shrunk */
    enum { F = 4 }; HDC m = CreateCompatibleDC(dc); void *bits; HBITMAP b = bitmap(dc, w * F, h * F, &bits); if (!b) { DeleteDC(m); return; }
    HGDIOBJ ob = SelectObject(m, b); RECT all = { 0, 0, w * F, h * F }; FillRect(m, &all, panel);
    HBRUSH e = CreateSolidBrush(edge), f = CreateSolidBrush(fill); HGDIOBJ op = SelectObject(m, GetStockObject(NULL_PEN)), obr = SelectObject(m, e);
    int t = thick * F, rr = round * 2 * F;
    RoundRect(m, 0, 0, w * F + 1, h * F + 1, rr, rr); SelectObject(m, f); RoundRect(m, t, t, w * F - t + 1, h * F - t + 1, rr - 2 * t, rr - 2 * t);
    SelectObject(m, obr); SelectObject(m, op); DeleteObject(e); DeleteObject(f);
    SetStretchBltMode(dc, HALFTONE); SetBrushOrgEx(dc, 0, 0, NULL); StretchBlt(dc, x, y, w, h, m, 0, 0, w * F, h * F, SRCCOPY);
    SelectObject(m, ob); DeleteObject(b); DeleteDC(m);
}
static void draw_button(const DRAWITEMSTRUCT *d) {
    RECT r = d->rcItem; bool off = d->itemState & ODS_DISABLED, down = d->itemState & ODS_SELECTED, over = d->hwndItem == hot && !off;
    bool focus = (d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT); int line = px(1) > 0 ? px(1) : 1;
    wchar_t t[64]; GetWindowTextW(d->hwndItem, t, 64);
    HDC m = CreateCompatibleDC(d->hDC); HBITMAP b = CreateCompatibleBitmap(d->hDC, r.right, r.bottom); HGDIOBJ ob = SelectObject(m, b), of = SelectObject(m, f_text);
    FillRect(m, &r, panel); SetBkMode(m, TRANSPARENT); COLORREF ink = CREAM;
    UINT flags = DT_SINGLELINE | DT_VCENTER | ((d->itemState & ODS_NOACCEL) ? DT_HIDEPREFIX : 0);
    if (d->hwndItem == show_c) {
        int s = px(16), y = (r.bottom - s) / 2;
        box(m, 0, y, s, s, px(3), CREAM, focus || over ? RGB(244, 196, 48) : RGB(120, 106, 96), focus || over ? 2 * line : line);
        if (show_on) {
            HPEN p = CreatePen(PS_SOLID, px(2), DARK); HGDIOBJ op = SelectObject(m, p);
            POINT v[3] = { { s * 4 / 16, y + s * 8 / 16 }, { s * 7 / 16, y + s * 11 / 16 }, { s * 12 / 16, y + s * 5 / 16 } }; Polyline(m, v, 3);
            SelectObject(m, op); DeleteObject(p);
        }
        r.left = s + px(8); flags |= DT_LEFT;
    } else {
        bool main_one = d->hwndItem == play_b;
        COLORREF fill = main_one ? (off ? RGB(58, 40, 38) : down ? RGB(168, 38, 22) : over ? RGB(234, 78, 52) : RGB(216, 53, 31))
                                 : (down ? RGB(38, 31, 33) : over ? RGB(72, 60, 62) : RGB(51, 42, 44));
        box(m, 0, 0, r.right, r.bottom, px(4), fill, focus ? RGB(244, 196, 48) : main_one ? fill : RGB(106, 90, 80), focus ? 2 * line : line);
        if (off) ink = RGB(140, 122, 116);
        flags |= DT_CENTER;
    }
    SetTextColor(m, ink); DrawTextW(m, t, -1, &r, flags);
    BitBlt(d->hDC, 0, 0, d->rcItem.right, d->rcItem.bottom, m, 0, 0, SRCCOPY);
    SelectObject(m, of); SelectObject(m, ob); DeleteObject(b); DeleteDC(m);
}
static LRESULT CALLBACK button_proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR u) {   /* light up under the mouse */
    (void)u;
    if (m == WM_MOUSEMOVE && hot != h) {
        HWND was = hot; hot = h; if (was) InvalidateRect(was, NULL, FALSE);
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 }; TrackMouseEvent(&t); InvalidateRect(h, NULL, FALSE);
    } else if (m == WM_MOUSELEAVE) { if (hot == h) hot = NULL; InvalidateRect(h, NULL, FALSE); }
    else if (m == WM_LBUTTONDBLCLK) m = WM_LBUTTONDOWN;    /* quick clicks count as clicks */
    else if (m == WM_NCDESTROY) RemoveWindowSubclass(h, button_proc, id);
    return DefSubclassProc(h, m, w, l);
}
static void check(void) {                                  /* look at the place in the box, say what is there */
    char msg[512]; wchar_t w[1024];
    ready = romset_open(settings.rom_path, msg, sizeof msg);
    to_wide(msg, w, 1024); SetWindowTextW(status, w); InvalidateRect(status, NULL, TRUE);
    EnableWindow(play_b, ready);
}
static void set_path(const wchar_t *w) {
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, settings.rom_path, sizeof settings.rom_path, NULL, NULL)) settings.rom_path[0] = 0;
    SetWindowTextW(path_box, w); SendMessageW(path_box, EM_SETSEL, 32767, 32767); check();
    if (ready) SetFocus(play_b);
}
static void browse(bool folder) {
    IFileOpenDialog *d = NULL; IShellItem *it = NULL; wchar_t *p = NULL;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) return;
    DWORD o = 0; IFileOpenDialog_GetOptions(d, &o);
    IFileOpenDialog_SetOptions(d, o | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    IFileOpenDialog_SetTitle(d, folder ? L"Choose the folder with your Rolling Thunder ROMs" : L"Choose your Rolling Thunder zip");
    if (!folder) { COMDLG_FILTERSPEC s[2] = { { L"Zip files", L"*.zip" }, { L"All files", L"*.*" } }; IFileOpenDialog_SetFileTypes(d, 2, s); }
    if (SUCCEEDED(IFileOpenDialog_Show(d, win)) && SUCCEEDED(IFileOpenDialog_GetResult(d, &it))) {
        if (SUCCEEDED(IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &p))) { set_path(p); CoTaskMemFree(p); }
        IShellItem_Release(it);
    }
    IFileOpenDialog_Release(d);
}
static bool pad_play(void) {                               /* A or Start on any gamepad, pressed while this window is in front */
    static SDL_Gamepad *pad[8]; static SDL_JoystickID id[8];
    SDL_UpdateGamepads();
    int n = 0; SDL_JoystickID *l = SDL_GetGamepads(&n); bool down = false;
    for (int i = 0; i < 8; i++) if (pad[i] && !SDL_GamepadConnected(pad[i])) { SDL_CloseGamepad(pad[i]); pad[i] = NULL; id[i] = 0; }
    for (int k = 0; l && k < n; k++) {
        int at = -1; for (int i = 0; i < 8; i++) if (id[i] == l[k]) at = i;
        for (int i = 0; i < 8 && at < 0; i++) if (!pad[i] && (pad[i] = SDL_OpenGamepad(l[k]))) { id[i] = l[k]; at = i; }
        if (at >= 0 && (SDL_GetGamepadButton(pad[at], SDL_GAMEPAD_BUTTON_SOUTH) || SDL_GetGamepadButton(pad[at], SDL_GAMEPAD_BUTTON_START))) down = true;
    }
    SDL_free(l);
    if (done) { for (int i = 0; i < 8; i++) if (pad[i]) { SDL_CloseGamepad(pad[i]); pad[i] = NULL; id[i] = 0; } return false; }
    if (GetForegroundWindow() != win) { armed = false; return false; }
    if (!down) { armed = true; return false; }
    if (!armed) return false;                              /* held since before: wait for it to be let go */
    armed = false; return true;
}
static void finish(bool go) {
    if (go && !ready) return;
    settings.launcher = show_on;
    play = go; done = true; DestroyWindow(win);
}
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case ID_ZIP: browse(false); break;
        case ID_FOLDER: browse(true); break;
        case ID_SHOW: show_on = !show_on; InvalidateRect(show_c, NULL, FALSE); break;
        case IDOK: finish(true); break;
        case IDCANCEL: finish(false); break;
        } return 0;
    case WM_DROPFILES: {
        wchar_t p[1024]; if (DragQueryFileW((HDROP)w, 0, p, 1024)) set_path(p);
        DragFinish((HDROP)w); SetForegroundWindow(h); return 0; }
    case WM_ERASEBKGND: paint_back((HDC)w); return 1;
    case WM_DRAWITEM: draw_button((const DRAWITEMSTRUCT *)l); return TRUE;
    case DM_GETDEFID: {                                    /* Enter: the button in focus, otherwise Play */
        HWND f = GetFocus(); int id = f == zip_b || f == folder_b || f == quit_b ? GetDlgCtrlID(f) : IDOK;
        return MAKELRESULT(id, DC_HASDEFID); }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)w; HWND c = (HWND)l; COLORREF ink = RGB(232, 220, 208);
        if (c == path_box) { SetTextColor(dc, RGB(34, 34, 34)); SetBkColor(dc, CREAM); return (LRESULT)cream; }
        if (c == title) ink = RGB(244, 196, 48);
        if (c == status) ink = ready ? RGB(143, 212, 138) : settings.rom_path[0] ? RGB(255, 150, 120) : RGB(190, 178, 168);
        SetTextColor(dc, ink); SetBkColor(dc, DARK); return (LRESULT)panel; }
    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)l; dpi = LOWORD(w); layout();
        SetWindowPos(h, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); return 0; }
    case WM_TIMER: if (pad_play()) finish(true); return 0;
    case WM_CLOSE: finish(false); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static HWND child(const wchar_t *cls, const wchar_t *text, DWORD style, int id) {
    return CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, win, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
}
bool launcher_run(void) {
    HINSTANCE in = GetModuleHandleW(NULL);
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_STANDARD_CLASSES }; InitCommonControlsEx(&ic);
    panel = CreateSolidBrush(DARK); cream = CreateSolidBrush(CREAM); load_poster();
    WNDCLASSEXW wc = { sizeof wc }; wc.lpfnWndProc = proc; wc.hInstance = in; wc.lpszClassName = L"RTLauncher";
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW); wc.hIcon = LoadIconW(in, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(in, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    RegisterClassExW(&wc);
    win = CreateWindowExW(0, L"RTLauncher", L"Rolling Thunder", STYLE, CW_USEDEFAULT, CW_USEDEFAULT, 400, 300, NULL, NULL, in, NULL);
    if (!win) return false;
    title = child(L"STATIC", L"Rolling Thunder", SS_NOPREFIX, 0);
    sub = child(L"STATIC", L"Where are your ROMs?\nChoose a zip or a folder, or drop one here.", SS_NOPREFIX, 0);
    path_box = child(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL | ES_READONLY, ID_PATH);
    zip_b = child(L"BUTTON", L"Choose &zip\x2026", WS_TABSTOP | BS_OWNERDRAW, ID_ZIP);
    folder_b = child(L"BUTTON", L"Choose &folder\x2026", WS_TABSTOP | BS_OWNERDRAW, ID_FOLDER);
    status = child(L"STATIC", L"", SS_NOPREFIX, 0);
    show_c = child(L"BUTTON", L"&Show this window at start", WS_TABSTOP | BS_OWNERDRAW, ID_SHOW);
    play_b = child(L"BUTTON", L"&Play", WS_TABSTOP | BS_OWNERDRAW, IDOK);
    quit_b = child(L"BUTTON", L"Quit", WS_TABSTOP | BS_OWNERDRAW, IDCANCEL);
    show_on = settings.launcher; hot = NULL;
    { HWND b[5] = { zip_b, folder_b, show_c, play_b, quit_b }; for (int i = 0; i < 5; i++) SetWindowSubclass(b[i], button_proc, 1, 0); }
    DragAcceptFiles(win, TRUE);
    done = play = armed = false;
    dpi = (int)window_dpi(win); layout();
    SIZE s = outer(); MONITORINFO mi = { sizeof mi }; GetMonitorInfoW(MonitorFromWindow(win, MONITOR_DEFAULTTOPRIMARY), &mi);
    SetWindowPos(win, NULL, (mi.rcWork.left + mi.rcWork.right - s.cx) / 2, (mi.rcWork.top + mi.rcWork.bottom - s.cy) / 2, s.cx, s.cy, SWP_NOZORDER);
    wchar_t w[1024]; to_wide(settings.rom_path, w, 1024); SetWindowTextW(path_box, w); check();
    SetFocus(ready ? play_b : zip_b);
    ShowWindow(win, SW_SHOW); SetForegroundWindow(win); SetTimer(win, 1, 30, NULL);
    MSG m;
    while (!done && GetMessageW(&m, NULL, 0, 0) > 0) if (!IsDialogMessageW(win, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    pad_play();                                            /* done: closes the gamepads, the game opens its own */
    if (f_big) DeleteObject(f_big);
    if (f_text) DeleteObject(f_text);
    f_big = f_text = NULL; DeleteObject(panel); DeleteObject(cream);
    if (back) { DeleteObject(back); back = NULL; }
    SDL_DestroySurface(poster); poster = NULL; UnregisterClassW(L"RTLauncher", in);
    if (SUCCEEDED(com)) CoUninitialize();
    if (play) settings_save();                             /* remember the place */
    return play;
}
#else
/* elsewhere: a message, then the system's own file window */
static SDL_AtomicInt got;
static void SDLCALL chosen(void *u, const char *const *files, int filter) {
    (void)u; (void)filter;
    if (files && files[0]) { SDL_strlcpy(settings.rom_path, files[0], sizeof settings.rom_path); SDL_SetAtomicInt(&got, 1); } else SDL_SetAtomicInt(&got, 2);
}
bool launcher_run(void) {
    char msg[512];
    while (!romset_open(settings.rom_path, msg, sizeof msg)) {
        const SDL_MessageBoxButtonData b[3] = { { 0, 1, "Choose zip" }, { 0, 2, "Choose folder" }, { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Quit" } };
        const SDL_MessageBoxData d = { SDL_MESSAGEBOX_INFORMATION, NULL, "Rolling Thunder", msg, 3, b, NULL }; int hit = 0;
        if (!SDL_ShowMessageBox(&d, &hit) || !hit) return false;
        const SDL_DialogFileFilter z[1] = { { "Zip files", "zip" } };
        SDL_SetAtomicInt(&got, 0);
        if (hit == 1) SDL_ShowOpenFileDialog(chosen, NULL, NULL, z, 1, NULL, false); else SDL_ShowOpenFolderDialog(chosen, NULL, NULL, NULL, false);
        while (!SDL_GetAtomicInt(&got)) { SDL_PumpEvents(); SDL_Delay(20); }
    }
    settings_save(); return true;
}
#endif
