// The editor on Windows: a bar (status, choices) and, below it, MuseScore's own window, embedded.
// MuseScore makes its window a child of the "host" area itself (Qt's foreign window parenting, see
// src/dawbridge); the plugin only sizes it, and takes it out again before its window goes.
#include "config.h"
#include "controller.h"

#include "public.sdk/source/common/pluginview.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#ifndef WM_DPICHANGED_AFTERPARENT
#define WM_DPICHANGED_AFTERPARENT 0x02E3
#endif

using namespace Steinberg;

namespace scorebridge {
namespace {

enum { kTimer = 1, kIdSeparate = 101, kIdMuseScore, kIdSound, kIdShow };

std::wstring widen(const std::string& s)
{
    if (s.empty()) {
        return {};
    }
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w)
{
    if (w.empty()) {
        return {};
    }
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

HINSTANCE moduleInstance()
{
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&moduleInstance), &m);
    return m;
}

UINT dpiOf(HWND w)
{
    using Fn = UINT(WINAPI*)(HWND);
    static Fn fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    const UINT dpi = fn ? fn(w) : 96;
    return dpi ? dpi : 96;
}

//! A file chooser; empty if cancelled
std::string chooseFile(HWND owner, const wchar_t* title, const wchar_t* filter, const std::string& startDir)
{
    wchar_t file[MAX_PATH * 4] = L"";
    const std::wstring dir = widen(startDir);
    OPENFILENAMEW ofn {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = DWORD(std::size(file));
    ofn.lpstrTitle = title;
    ofn.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    return GetOpenFileNameW(&ofn) ? narrow(file) : std::string();
}

class WinView : public CPluginView
{
public:
    explicit WinView(Controller* controller)
        : CPluginView(nullptr), m_controller(controller)
    {
        ViewRect r(0, 0, 1200, 820);
        setRect(r);
        m_controller->addRef();
        m_separate = setting("separateWindow", "0") == "1";
    }

    ~WinView() override { m_controller->release(); }

    tresult PLUGIN_API isPlatformTypeSupported(FIDString type) override
    {
        return std::strcmp(type, kPlatformTypeHWND) == 0 ? kResultTrue : kResultFalse;
    }

    tresult PLUGIN_API attached(void* parent, FIDString type) override
    {
        if (isPlatformTypeSupported(type) != kResultTrue) {
            return kResultFalse;
        }
        registerClasses();
        HINSTANCE inst = moduleInstance();
        m_wnd = CreateWindowExW(0, L"ScoreBridgeView1", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0,
                                rect.getWidth(), rect.getHeight(), static_cast<HWND>(parent), nullptr, inst, this);
        m_host = CreateWindowExW(0, L"ScoreBridgeHost1", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 10, 10,
                                 m_wnd, nullptr, inst, this);
        m_status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP | SS_ENDELLIPSIS
                                   | SS_CENTERIMAGE, 0, 0, 10, 10, m_wnd, nullptr, inst, nullptr);
        m_btnShow = button(L"Mostra MuseScore", kIdShow, BS_PUSHBUTTON);
        m_btnSeparate = button(L"Finestra separata", kIdSeparate, BS_AUTOCHECKBOX);
        m_btnMuseScore = button(L"MuseScore…", kIdMuseScore, BS_PUSHBUTTON);
        m_btnSound = button(L"Suoni…", kIdSound, BS_PUSHBUTTON);
        SendMessageW(m_btnSeparate, BM_SETCHECK, m_separate ? BST_CHECKED : BST_UNCHECKED, 0);
        applyFont();
        layout();
        SetTimer(m_wnd, kTimer, 200, nullptr);
        CPluginView::attached(parent, type);
        openEditor();
        update();
        return kResultOk;
    }

    tresult PLUGIN_API removed() override
    {
        if (m_wnd) {
            KillTimer(m_wnd, kTimer);
            release(true);
            DestroyWindow(m_wnd);
            m_wnd = m_host = nullptr;
        }
        if (m_font) {
            DeleteObject(m_font);
            m_font = nullptr;
        }
        return CPluginView::removed();
    }

    tresult PLUGIN_API onSize(ViewRect* r) override
    {
        CPluginView::onSize(r);
        if (m_wnd && r) {
            SetWindowPos(m_wnd, nullptr, 0, 0, r->getWidth(), r->getHeight(), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
            layout();
        }
        return kResultTrue;
    }

    tresult PLUGIN_API canResize() override { return kResultTrue; }

    tresult PLUGIN_API checkSizeConstraint(ViewRect* r) override
    {
        if (r) {
            r->right = std::max(r->right, r->left + 640);
            r->bottom = std::max(r->bottom, r->top + 360);
        }
        return kResultTrue;
    }

private:
    HWND button(const wchar_t* text, int id, DWORD style)
    {
        return CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, 0, 0, 10, 10, m_wnd,
                               reinterpret_cast<HMENU>(INT_PTR(id)), moduleInstance(), nullptr);
    }

    static void registerClasses()
    {
        static bool done = false;
        if (done) {
            return;
        }
        WNDCLASSEXW wc {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &WinView::proc;
        wc.hInstance = moduleInstance();
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"ScoreBridgeView1";
        RegisterClassExW(&wc);
        wc.lpfnWndProc = &WinView::hostProc;
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_APPWORKSPACE + 1);
        wc.lpszClassName = L"ScoreBridgeHost1";
        RegisterClassExW(&wc);
        done = true;
    }

    int scale(int px) const { return MulDiv(px, int(dpiOf(m_wnd)), 96); }

    void applyFont()
    {
        NONCLIENTMETRICSW m {};
        m.cbSize = sizeof(m);
        SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(m), &m, 0);
        m.lfMessageFont.lfHeight = -MulDiv(9, int(dpiOf(m_wnd)), 72);
        m_font = CreateFontIndirectW(&m.lfMessageFont);
        for (HWND w : { m_status, m_btnShow, m_btnSeparate, m_btnMuseScore, m_btnSound }) {
            SendMessageW(w, WM_SETFONT, WPARAM(m_font), TRUE);
        }
    }

    void layout()
    {
        RECT rc;
        GetClientRect(m_wnd, &rc);
        const int bar = scale(36), pad = scale(6), h = bar - 2 * pad;
        int x = rc.right - pad;
        auto place = [&](HWND w, int width) {
            x -= width;
            MoveWindow(w, x, pad, width, h, TRUE);
            x -= pad;
        };
        place(m_btnSound, scale(80));
        place(m_btnMuseScore, scale(100));
        place(m_btnSeparate, scale(130));
        place(m_btnShow, scale(130));
        MoveWindow(m_status, pad * 2, pad, std::max(0, x - pad * 2), h, TRUE);
        MoveWindow(m_host, 0, bar, rc.right, std::max<LONG>(0, rc.bottom - bar), TRUE);
        fitChild();
    }

    void fitChild()
    {
        const HWND child = reinterpret_cast<HWND>(m_controller->bridge() ? m_controller->bridge()->museScoreWindow() : 0);
        if (!child || !IsWindow(child) || GetParent(child) != m_host) {
            return;
        }
        RECT rc, cr;
        GetClientRect(m_host, &rc);
        GetWindowRect(child, &cr);
        if (cr.right - cr.left != rc.right || cr.bottom - cr.top != rc.bottom) {
            SetWindowPos(child, nullptr, 0, 0, rc.right, rc.bottom, SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        }
    }

    void openEditor()
    {
        if (Bridge* b = m_controller->bridge()) {
            b->open(m_separate ? 0 : reinterpret_cast<uintptr_t>(m_host));
        }
    }

    //! MuseScore's window leaves ours (before ours goes, or when it becomes a window of its own)
    void release(bool hide)
    {
        Bridge* b = m_controller->bridge();
        if (!b) {
            return;
        }
        const HWND child = reinterpret_cast<HWND>(b->museScoreWindow());
        if (hide) {
            b->hide();
        }
        if (!child || !IsWindow(child) || GetParent(child) != m_host) {
            return;
        }
        // MuseScore takes it out itself; meanwhile answer what it sends to our thread
        const DWORD until = GetTickCount() + 1500;
        while (GetParent(child) == m_host && GetTickCount() < until) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_SENDMESSAGE);
            MSG msg;
            PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        }
        if (IsWindow(child) && GetParent(child) == m_host) {   // it did not: never let it be destroyed with ours
            ShowWindow(child, SW_HIDE);
            SetParent(child, nullptr);
        }
    }

    void update()
    {
        std::string text;
        if (Bridge* b = m_controller->bridge()) {
            text = b->statusText();
            const auto st = b->state();
            EnableWindow(m_btnShow, st != Bridge::State::Starting);
            SetWindowTextW(m_btnShow, st == Bridge::State::Connected ? L"Mostra MuseScore" : L"Apri MuseScore");
        } else {
            text = "Il plugin non è collegato al suo motore audio (host non supportato)";
        }
        if (Shared* s = m_controller->shared()) {
            const std::string sound = s->soundStatus();
            if (!sound.empty()) {
                text += "    Suoni: " + sound;
            }
        }
        if (text != m_lastStatus) {
            SetWindowTextW(m_status, widen(text).c_str());
            m_lastStatus = text;
        }
        fitChild();
    }

    void command(int id)
    {
        switch (id) {
        case kIdShow:
            openEditor();
            break;
        case kIdSeparate:
            m_separate = SendMessageW(m_btnSeparate, BM_GETCHECK, 0, 0) == BST_CHECKED;
            setSetting("separateWindow", m_separate ? "1" : "0");
            if (m_separate) {
                release(false);
            }
            openEditor();
            break;
        case kIdMuseScore: {
            const std::string exe = chooseFile(m_wnd, L"Scegli MuseScore (MuseScore4.exe della versione Drive)",
                                               L"MuseScore\0*.exe\0", "");
            if (!exe.empty()) {
                setChosenMuseScore(exe);
                if (Bridge* b = m_controller->bridge()) {
                    release(false);
                    b->restart();
                }
            }
            break;
        }
        case kIdSound: {
            const auto ms = findMuseScore();
            const std::string sf = chooseFile(m_wnd, L"Scegli i suoni (SoundFont)", L"SoundFont\0*.sf2;*.sf3\0",
                                              ms.soundFontDirs.empty() ? "" : ms.soundFontDirs.front());
            if (!sf.empty() && m_controller->shared()) {
                // MuseScore's own MS Basic is the default: choosing it again goes back to the default
                m_controller->shared()->setSoundFont(sf == ms.soundFont ? std::string() : sf);
            }
            break;
        }
        default:
            break;
        }
    }

    static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg == WM_NCCREATE) {
            SetWindowLongPtrW(w, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
        }
        auto* self = reinterpret_cast<WinView*>(GetWindowLongPtrW(w, GWLP_USERDATA));
        if (self) {
            switch (msg) {
            case WM_TIMER:
                self->update();
                return 0;
            case WM_SIZE:
                if (self->m_host) {
                    self->layout();
                }
                return 0;
            case WM_COMMAND:
                if (HIWORD(wp) == BN_CLICKED) {
                    self->command(LOWORD(wp));
                }
                return 0;
            case WM_DPICHANGED_AFTERPARENT:
                if (self->m_font) {
                    DeleteObject(self->m_font);
                }
                self->applyFont();
                self->layout();
                return 0;
            default:
                break;
            }
        }
        return DefWindowProcW(w, msg, wp, lp);
    }

    static LRESULT CALLBACK hostProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg == WM_NCCREATE) {
            SetWindowLongPtrW(w, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
        }
        auto* self = reinterpret_cast<WinView*>(GetWindowLongPtrW(w, GWLP_USERDATA));
        if (self && msg == WM_SIZE) {
            self->fitChild();
            return 0;
        }
        if (msg == WM_PAINT) {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(w, &ps);
            RECT rc;
            GetClientRect(w, &rc);
            FillRect(dc, &rc, reinterpret_cast<HBRUSH>(COLOR_APPWORKSPACE + 1));
            if (self) {
                SetBkMode(dc, TRANSPARENT);
                SelectObject(dc, self->m_font);
                const wchar_t* text = self->m_separate ? L"MuseScore è in una finestra separata"
                                                       : L"La partitura si apre qui…";
                DrawTextW(dc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            EndPaint(w, &ps);
            return 0;
        }
        return DefWindowProcW(w, msg, wp, lp);
    }

    Controller* m_controller;
    HWND m_wnd = nullptr, m_host = nullptr, m_status = nullptr;
    HWND m_btnShow = nullptr, m_btnSeparate = nullptr, m_btnMuseScore = nullptr, m_btnSound = nullptr;
    HFONT m_font = nullptr;
    bool m_separate = false;
    std::string m_lastStatus;
};
}

IPlugView* createEditorView(Controller* controller)
{
    return new WinView(controller);
}
}
