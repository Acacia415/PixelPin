// Native rendering for the three interactive NSIS pages. NSIS retains directory validation,
// section selection, keyboard navigation, progress reporting and the installation lifecycle.
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <cstdlib>
#include <initializer_list>

namespace {

// NSIS Unicode plug-in ABI. Each argument belongs to the plug-in after it is popped.
struct Stack {
    Stack* next;
    wchar_t text[1];
};

template<int N>
void pop(Stack** stack, wchar_t (&text)[N]) {
    auto* item = *stack;
    if (!item) return;
    lstrcpynW(text, item->text, N);
    *stack = item->next;
    GlobalFree(item);
}

int number(Stack** stack) {
    wchar_t argument[32]{};
    pop(stack, argument);
    return static_cast<int>(wcstoul(argument, nullptr, 10));
}

struct Theme {
    int dpi = 96;
    bool dark = false;
    bool contrast = false;
    COLORREF top, bottom, panel, border, ink, muted, accent, field, hover;
    HFONT heading, normal, small;
    HBRUSH panelBrush, fieldBrush, windowBrush;
    wchar_t title[128], description[256], version[64];
    HWND frame, page;
    int stage;
};

Theme ui;

int px(int dip) { return MulDiv(dip, ui.dpi, 96); }

HFONT font(int size, int weight) {
    return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
}

void initialize(HWND frame) {
    ui.frame = frame;
    HDC dc = GetDC(frame);
    ui.dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(frame, dc);
    HIGHCONTRASTW hc{sizeof(hc)};
    ui.contrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) &&
                  (hc.dwFlags & HCF_HIGHCONTRASTON);
    DWORD light = 1, length = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &length);
    ui.dark = light == 0 && !ui.contrast;
    auto color = [](COLORREF day, COLORREF night, int system) {
        return ui.contrast ? GetSysColor(system) : ui.dark ? night : day;
    };
    ui.top = color(RGB(246,249,253), RGB(30,40,54), COLOR_WINDOW);
    ui.bottom = color(RGB(222,234,249), RGB(24,34,48), COLOR_WINDOW);
    ui.panel = color(RGB(250,252,255), RGB(39,51,68), COLOR_WINDOW);
    ui.field = color(RGB(255,255,255), RGB(23,33,47), COLOR_WINDOW);
    ui.border = color(RGB(194,210,230), RGB(72,93,117), COLOR_WINDOWTEXT);
    ui.ink = color(RGB(27,45,68), RGB(234,242,252), COLOR_WINDOWTEXT);
    ui.muted = color(RGB(67,87,112), RGB(185,206,229), COLOR_WINDOWTEXT);
    ui.accent = color(RGB(25,103,203), RGB(35,105,197), COLOR_HIGHLIGHT);
    ui.hover = color(RGB(231,241,255), RGB(53,73,97), COLOR_HIGHLIGHT);
    ui.heading = font(23, FW_SEMIBOLD);
    ui.normal = font(14, FW_NORMAL);
    ui.small = font(13, FW_NORMAL);
    ui.panelBrush = CreateSolidBrush(ui.panel);
    ui.fieldBrush = CreateSolidBrush(ui.field);
    ui.windowBrush = CreateSolidBrush(ui.bottom);
    BOOL dark = ui.dark;
    if (FAILED(DwmSetWindowAttribute(frame, 20, &dark, sizeof(dark))))
        DwmSetWindowAttribute(frame, 19, &dark, sizeof(dark));

    RECT client{}, outer{};
    GetClientRect(frame, &client);
    GetWindowRect(frame, &outer);
    const int width = px(548) + outer.right - outer.left - client.right;
    const int height = px(390) + outer.bottom - outer.top - client.bottom;
    SetWindowPos(frame, nullptr, (outer.left + outer.right - width) / 2,
                 (outer.top + outer.bottom - height) / 2, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

void box(HDC dc, RECT r, COLORREF fill, COLORREF edge, int radius) {
    auto pen = CreatePen(PS_SOLID, px(1), edge);
    auto brush = CreateSolidBrush(fill);
    auto oldPen = SelectObject(dc, pen);
    auto oldBrush = SelectObject(dc, brush);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, px(radius * 2), px(radius * 2));
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

void drawPage(HDC dc, RECT area) {
    auto vertex = [](LONG x, LONG y, COLORREF c) {
        return TRIVERTEX{x, y, COLOR16(GetRValue(c) << 8), COLOR16(GetGValue(c) << 8),
                         COLOR16(GetBValue(c) << 8), 0};
    };
    TRIVERTEX vertices[] = {vertex(0, 0, ui.top), vertex(area.right, area.bottom, ui.bottom)};
    GRADIENT_RECT gradient{0, 1};
    GradientFill(dc, vertices, 2, &gradient, 1, GRADIENT_FILL_RECT_V);
    box(dc, {px(24), px(107), px(524), px(319)}, ui.panel, ui.border, 12);
    auto icon = reinterpret_cast<HICON>(SendMessageW(ui.frame, WM_GETICON, ICON_BIG, 0));
    if (!icon) icon = reinterpret_cast<HICON>(GetClassLongPtrW(ui.frame, GCLP_HICON));
    const auto brand = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(103),
                                                      IMAGE_ICON, px(52), px(52), LR_SHARED));
    if (brand) icon = brand;
    if (icon) DrawIconEx(dc, px(28), px(27), icon, px(52), px(52), 0, nullptr, DI_NORMAL);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, ui.ink);
    const auto old = SelectObject(dc, ui.heading);
    RECT title{px(96), px(19), px(407), px(55)};
    DrawTextW(dc, ui.title, -1, &title, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    SelectObject(dc, ui.small);
    SetTextColor(dc, ui.muted);
    RECT version{px(375), px(19), px(517), px(55)};
    DrawTextW(dc, ui.version, -1, &version, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    RECT desc{px(96), px(58), px(518), px(102)};
    DrawTextW(dc, ui.description, -1, &desc, DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    if (ui.stage == 0) {
        const auto edit = GetDlgItem(ui.page, 1019);
        box(dc, {px(43), px(151), px(400), px(187)}, ui.field, GetFocus() == edit ? ui.accent : ui.border, 6);
    }
}

LRESULT CALLBACK paintButton(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (message == BM_SETCHECK || message == WM_LBUTTONUP || message == WM_KEYUP)
        InvalidateRect(window, nullptr, FALSE);
    if (message == WM_MOUSEMOVE || message == WM_MOUSELEAVE || message == WM_ENABLE ||
        message == WM_SETFOCUS || message == WM_KILLFOCUS) InvalidateRect(window, nullptr, FALSE);
    if (message != WM_PAINT && message != WM_PRINTCLIENT) return DefSubclassProc(window, message, w, l);
    PAINTSTRUCT ps{};
    HDC dc = message == WM_PAINT ? BeginPaint(window, &ps) : reinterpret_cast<HDC>(w);
    RECT r{};
    GetClientRect(window, &r);
    const int state = int(SendMessageW(window, BM_GETSTATE, 0, 0));
    const bool enabled = IsWindowEnabled(window);
    const bool check = (GetWindowLongW(window, GWL_STYLE) & BS_TYPEMASK) == BS_AUTOCHECKBOX;
    const bool primary = GetDlgCtrlID(window) == IDOK && enabled;
    const bool hot = enabled && (state & (BST_HOT | BST_PUSHED));
    FillRect(dc, &r, GetParent(window) == ui.frame ? ui.windowBrush : ui.panelBrush);
    const COLORREF bg = primary ? (hot ? RGB(16,85,176) : ui.accent) : hot ? ui.hover : ui.panel;
    if (check) {
        const bool selected = SendMessageW(window, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const int y = (r.bottom - px(16)) / 2;
        box(dc, {0, y, px(16), y + px(16)}, selected ? ui.accent : ui.field,
            hot || selected ? ui.accent : ui.muted, 4);
        if (selected) {
            auto pen = CreatePen(PS_SOLID, px(2), RGB(255,255,255));
            auto prev = SelectObject(dc, pen);
            MoveToEx(dc, px(4), y + px(8), nullptr);
            LineTo(dc, px(7), y + px(11));
            LineTo(dc, px(12), y + px(5));
            SelectObject(dc, prev);
            DeleteObject(pen);
        }
        r.left += px(24);
    } else {
        box(dc, r, bg, primary ? bg : GetFocus() == window ? ui.accent : ui.border, 6);
    }
    SetTextColor(dc, primary ? RGB(255,255,255) : enabled ? ui.ink : ui.muted);
    SetBkMode(dc, TRANSPARENT);
    const auto old = SelectObject(dc, ui.normal);
    wchar_t text[128]{};
    GetWindowTextW(window, text, 128);
    DrawTextW(dc, text, -1, &r, (check ? DT_LEFT : DT_CENTER) | DT_SINGLELINE | DT_VCENTER | DT_HIDEPREFIX);
    SelectObject(dc, old);
    if (GetFocus() == window && !(SendMessageW(window, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        InflateRect(&r, -px(4), -px(4));
        DrawFocusRect(dc, &r);
    }
    if (message == WM_PAINT) EndPaint(window, &ps);
    return 0;
}

LRESULT CALLBACK paintSurface(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (message == WM_ERASEBKGND || message == WM_PRINTCLIENT) {
        RECT area{};
        GetClientRect(window, &area);
        if (window == ui.frame) FillRect(reinterpret_cast<HDC>(w), &area, ui.windowBrush);
        else drawPage(reinterpret_cast<HDC>(w), area);
        return 1;
    }
    if (message == WM_CTLCOLOREDIT || message == WM_CTLCOLORSTATIC || message == WM_CTLCOLORBTN) {
        const bool edit = message == WM_CTLCOLOREDIT;
        HDC dc = reinterpret_cast<HDC>(w);
        SetTextColor(dc, ui.ink);
        SetBkColor(dc, edit ? ui.field : ui.panel);
        return reinterpret_cast<LRESULT>(edit ? ui.fieldBrush : ui.panelBrush);
    }
    if (message == WM_COMMAND && LOWORD(w) == 1019 &&
        (HIWORD(w) == EN_SETFOCUS || HIWORD(w) == EN_KILLFOCUS)) InvalidateRect(window, nullptr, TRUE);
    if (message == WM_NCDESTROY && window == ui.frame) {
        DeleteObject(ui.normal);
        DeleteObject(ui.heading);
        DeleteObject(ui.small);
        DeleteObject(ui.panelBrush);
        DeleteObject(ui.windowBrush);
        DeleteObject(ui.fieldBrush);
    }
    return DefSubclassProc(window, message, w, l);
}

void place(HWND control, int x, int y, int width, int height, HFONT typeface = nullptr) {
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(typeface ? typeface : ui.normal), FALSE);
    SetWindowPos(control, nullptr, px(x), px(y), px(width), px(height), SWP_NOZORDER | SWP_NOACTIVATE);
}

void button(HWND control, int x, int y, int width) {
    place(control, x, y, width, 36);
    if (!ui.contrast) SetWindowSubclass(control, paintButton, 1, 0);
}

HWND newControl(const wchar_t* kind, const wchar_t* text, DWORD style, int id) {
    return CreateWindowExW(0, kind, text, WS_VISIBLE | WS_CHILD | style, 0, 0, 0, 0, ui.page,
                           reinterpret_cast<HMENU>(id), GetModuleHandleW(nullptr), nullptr);
}

void setupOptions(Stack** stack) {
    wchar_t path[64]{}, desktop[128]{}, startup[128]{};
    pop(stack, path);
    pop(stack, desktop);
    pop(stack, startup);
    ShowWindow(GetDlgItem(ui.page, 1006), SW_HIDE);
    ShowWindow(GetDlgItem(ui.page, 1020), SW_HIDE);
    place(newControl(L"STATIC", path, SS_LEFT, 2000), 44, 123, 400, 23);
    auto edit = GetDlgItem(ui.page, 1019);
    SetWindowLongPtrW(edit, GWL_EXSTYLE, GetWindowLongPtrW(edit, GWL_EXSTYLE) & ~WS_EX_CLIENTEDGE);
    SetWindowLongPtrW(edit, GWL_STYLE, GetWindowLongPtrW(edit, GWL_STYLE) & ~WS_BORDER);
    place(edit, 53, 159, 336, 21);
    SetWindowPos(edit, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    button(GetDlgItem(ui.page, 1001), 410, 151, 94);
    place(GetDlgItem(ui.page, 1023), 44, 196, 227, 22, ui.small);
    place(GetDlgItem(ui.page, 1024), 277, 196, 227, 22, ui.small);
    button(newControl(L"BUTTON", desktop, BS_AUTOCHECKBOX | WS_TABSTOP, 2001), 44, 226, 445);
    button(newControl(L"BUTTON", startup, BS_AUTOCHECKBOX | WS_TABSTOP, 2002), 44, 266, 445);
}

void setupProgress() {
    const auto bar = GetDlgItem(ui.page, 1004);
    place(bar, 44, 130, 460, 9);
    if (!ui.contrast) {
        SetWindowTheme(bar, L"", L"");
        SendMessageW(bar, PBM_SETBKCOLOR, 0, ui.border);
        SendMessageW(bar, PBM_SETBARCOLOR, 0, ui.accent);
    }
    place(GetDlgItem(ui.page, 1006), 44, 149, 460, 25, ui.small);
    button(GetDlgItem(ui.page, 1027), 44, 185, 155);
    auto log = GetDlgItem(ui.page, 1016);
    place(log, 44, 178, 460, 124, ui.small);
    ListView_SetBkColor(log, ui.panel);
    ListView_SetTextBkColor(log, ui.panel);
    ListView_SetTextColor(log, ui.ink);
}

void setupFinish(Stack** stack) {
    auto run = reinterpret_cast<HWND>(number(stack));
    for (auto child = GetWindow(ui.page, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        if (child != run) ShowWindow(child, SW_HIDE);
    }
    button(run, 44, 237, 445);
    wchar_t path[1024]{}, location[64]{}, ready[128]{};
    pop(stack, path);
    pop(stack, location);
    pop(stack, ready);
    place(newControl(L"STATIC", location, SS_LEFT, 2004), 44, 133, 460, 22, ui.small);
    auto started = newControl(L"STATIC", ready, SS_LEFT, 2005);
    place(started, 44, 237, 460, 50);
    ShowWindow(started, SW_HIDE);
    place(newControl(L"STATIC", path, SS_LEFT | SS_PATHELLIPSIS | SS_NOPREFIX, 2003), 44, 162, 460, 30);
}

}  // namespace

extern "C" __declspec(dllexport) void __cdecl Page(HWND frame, int, wchar_t*, Stack** stack, void*) {
    if (!ui.frame) {
        initialize(frame);
        SetWindowSubclass(frame, paintSurface, 1, 0);
    }
    ui.page = reinterpret_cast<HWND>(number(stack));
    ui.stage = number(stack);
    pop(stack, ui.version);
    pop(stack, ui.title);
    pop(stack, ui.description);
    for (int id : {3, 1028, 1034, 1035, 1037, 1038, 1039, 1045, 1256})
        ShowWindow(GetDlgItem(frame, id), SW_HIDE);
    SetWindowSubclass(ui.page, paintSurface, 1, 0);
    place(ui.page, 0, 0, 548, 328);
    button(GetDlgItem(frame, 1), 405, 337, 119);
    button(GetDlgItem(frame, 2), 300, 337, 94);
    if (ui.stage == 0) setupOptions(stack);
    if (ui.stage == 1) setupProgress();
    if (ui.stage == 2) {
        setupFinish(stack);
        ShowWindow(GetDlgItem(frame, 2), SW_HIDE);
    }
    RedrawWindow(frame, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
}
