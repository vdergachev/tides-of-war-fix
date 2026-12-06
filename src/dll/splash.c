#include <windows.h>
#include <stdint.h>
#include "splash.h"
#include "patch.h"
#include "log.h"

/* Developer tunables: physical client fractions, no ini settings. */
#define SPLASH_FADE_IN_MS   600
#define SPLASH_HOLD_MS      2600
#define SPLASH_FADE_OUT_MS  1200
#define SPLASH_FRAME_MS     16
#define SPLASH_LINE1_HEIGHT 0.035f
#define SPLASH_LINE2_HEIGHT 0.022f
#define SPLASH_LINE_GAP     0.008f
#define SPLASH_MARGIN_X     0.05f
#define SPLASH_MARGIN_Y     0.05f
#define SPLASH_FONT         L"Segoe UI"
#define SPLASH_LINE1_WEIGHT FW_SEMIBOLD
#define SPLASH_LINE2_WEIGHT FW_NORMAL
#define SPLASH_LINE1_COLOR  RGB(225, 225, 225)
#define SPLASH_LINE2_COLOR  RGB(160, 160, 160)
#define SPLASH_ENABLED      1
#define SPLASH_SMOOTHSTEP   1

#define SPLASH_TOTAL_MS       (SPLASH_FADE_IN_MS + SPLASH_HOLD_MS + SPLASH_FADE_OUT_MS)
#define SPLASH_INTRO_CALL     0x427894
#define SPLASH_INTRO_ORIGINAL 0x42c850
#define SPLASH_CWND_HWND      32
#define SPLASH_CLASS          L"TowFixAuthorSplash"
#define SPLASH_LINE1          L"Tides of War fix by Vladimir Dergachev"
#define SPLASH_LINE2          L"github.com/vdergachev/tides-of-war-fix"

static const uint8_t SPLASH_INTRO_BYTES[] = {0xe8, 0xb7, 0x4f, 0x00, 0x00};
static int g_attempted;

typedef struct {
    HWND owner;
    HDC buffer;
    HBITMAP bitmap;
    HGDIOBJ previous_bitmap;
    HFONT font1;
    HFONT font2;
    int width;
    int height;
    int failed;
    int closing;
} splash_state;

static int splash_pixel(float value)
{
    return (int)(value + 0.5f);
}

static HFONT splash_font(int height, int weight)
{
    return CreateFontW(-max(height, 1), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, SPLASH_FONT);
}

static void splash_release(splash_state *state)
{
    if (state->previous_bitmap) {
        SelectObject(state->buffer, state->previous_bitmap);
    }
    if (state->bitmap) {
        DeleteObject(state->bitmap);
    }
    if (state->font1) {
        DeleteObject(state->font1);
    }
    if (state->font2) {
        DeleteObject(state->font2);
    }
    if (state->buffer) {
        DeleteDC(state->buffer);
    }
    state->previous_bitmap = NULL;
    state->bitmap = NULL;
    state->font1 = NULL;
    state->font2 = NULL;
    state->buffer = NULL;
}

static int splash_surface(splash_state *state, int width, int height)
{
    splash_release(state);
    state->width = width;
    state->height = height;
    HDC screen = GetDC(NULL);
    if (!screen) {
        return 0;
    }
    state->buffer = CreateCompatibleDC(screen);
    state->bitmap = CreateCompatibleBitmap(screen, width, height);
    ReleaseDC(NULL, screen);
    if (!state->buffer || !state->bitmap) {
        return 0;
    }
    state->previous_bitmap = SelectObject(state->buffer, state->bitmap);
    if (!state->previous_bitmap || state->previous_bitmap == HGDI_ERROR) {
        state->previous_bitmap = NULL;
        return 0;
    }
    state->font1 = splash_font(splash_pixel((float)height * SPLASH_LINE1_HEIGHT), SPLASH_LINE1_WEIGHT);
    state->font2 = splash_font(splash_pixel((float)height * SPLASH_LINE2_HEIGHT), SPLASH_LINE2_WEIGHT);
    return state->font1 && state->font2;
}

static float splash_intensity(DWORD elapsed)
{
    float value = 1.0f;
    if (elapsed < SPLASH_FADE_IN_MS) {
        value = (float)elapsed / (float)SPLASH_FADE_IN_MS;
    } else if (elapsed >= SPLASH_FADE_IN_MS + SPLASH_HOLD_MS) {
        value = (float)(SPLASH_TOTAL_MS - min(elapsed, SPLASH_TOTAL_MS)) / (float)SPLASH_FADE_OUT_MS;
    }
    return SPLASH_SMOOTHSTEP ? value * value * (3.0f - 2.0f * value) : value;
}

static COLORREF splash_color(COLORREF target, float intensity)
{
    return RGB(splash_pixel((float)GetRValue(target) * intensity),
               splash_pixel((float)GetGValue(target) * intensity),
               splash_pixel((float)GetBValue(target) * intensity));
}

static int splash_text(splash_state *state, HFONT font, const WCHAR *text, RECT *rect, COLORREF color)
{
    HGDIOBJ previous = SelectObject(state->buffer, font);
    if (!previous || previous == HGDI_ERROR) {
        return 0;
    }
    int ok = SetTextColor(state->buffer, color) != CLR_INVALID &&
             DrawTextW(state->buffer, text, -1, rect, DT_RIGHT | DT_SINGLELINE | DT_NOPREFIX) != 0;
    SelectObject(state->buffer, previous);
    return ok;
}

static int splash_render(splash_state *state, DWORD elapsed)
{
    RECT client = {0, 0, state->width, state->height};
    if (!FillRect(state->buffer, &client, (HBRUSH)GetStockObject(BLACK_BRUSH)) ||
        !SetBkMode(state->buffer, TRANSPARENT)) {
        return 0;
    }

    /* DT_CALCRECT includes each font's cell height, keeping the whole block anchored. */
    RECT line1 = {0};
    RECT line2 = {0};
    HGDIOBJ previous = SelectObject(state->buffer, state->font1);
    if (!previous || previous == HGDI_ERROR) {
        return 0;
    }
    int h1 = DrawTextW(state->buffer, SPLASH_LINE1, -1, &line1, DT_CALCRECT | DT_SINGLELINE);
    SelectObject(state->buffer, state->font2);
    int h2 = DrawTextW(state->buffer, SPLASH_LINE2, -1, &line2, DT_CALCRECT | DT_SINGLELINE);
    SelectObject(state->buffer, previous);
    if (!h1 || !h2) {
        return 0;
    }
    int right = state->width - splash_pixel((float)state->width * SPLASH_MARGIN_X);
    int bottom = state->height - splash_pixel((float)state->height * SPLASH_MARGIN_Y);
    int gap = splash_pixel((float)state->height * SPLASH_LINE_GAP);
    SetRect(&line2, 0, bottom - h2, right, bottom);
    SetRect(&line1, 0, line2.top - gap - h1, right, line2.top - gap);
    float intensity = splash_intensity(elapsed);
    return splash_text(state, state->font1, SPLASH_LINE1, &line1,
                       splash_color(SPLASH_LINE1_COLOR, intensity)) &&
           splash_text(state, state->font2, SPLASH_LINE2, &line2,
                       splash_color(SPLASH_LINE2_COLOR, intensity));
}

static LRESULT CALLBACK splash_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp)
{
    splash_state *state = (splash_state *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (message == WM_NCCREATE) {
        state = (splash_state *)((CREATESTRUCTW *)lp)->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)state);
    }
    if (state && message == WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(hwnd, &paint);
        if (!dc || !BitBlt(dc, 0, 0, state->width, state->height, state->buffer, 0, 0, SRCCOPY)) {
            state->failed = 1;
        }
        EndPaint(hwnd, &paint);
        return 0;
    }
    if (message == WM_ERASEBKGND) {
        return 1;
    }
    if (message == WM_MOUSEACTIVATE) {
        return MA_NOACTIVATEANDEAT;
    }
    if (state && (message == WM_CLOSE || (message == WM_SYSCOMMAND && (wp & 0xfff0) == SC_CLOSE))) {
        state->closing = 1;
        SendMessageW(state->owner, WM_CLOSE, 0, 0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wp, lp);
}

static int splash_input(const MSG *message)
{
    return (message->message >= WM_KEYFIRST && message->message <= WM_KEYLAST) ||
           (message->message >= WM_MOUSEFIRST && message->message <= WM_MOUSELAST) ||
           (message->message >= WM_NCMOUSEMOVE && message->message <= WM_NCXBUTTONDBLCLK) ||
           message->message == WM_INPUT || message->message == WM_APPCOMMAND;
}

/* Returns false on quit/close. Other game messages (including paint/timers) still run. */
static int splash_messages(splash_state *state, int *quit, int *quit_code)
{
    MSG message;
    while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT) {
            *quit = 1;
            *quit_code = (int)message.wParam;
            return 0;
        }
        if (message.message == WM_SYSKEYDOWN && message.wParam == VK_F4 && (message.lParam & (1L << 29))) {
            SendMessageW(state->owner, WM_SYSCOMMAND, SC_CLOSE, 0);
            return 0;
        }
        /* Dropping nonclient mouse input must not disable the frame's Close button. */
        if (message.hwnd == state->owner && message.message == WM_NCLBUTTONDOWN &&
            message.wParam == HTCLOSE) {
            SendMessageW(state->owner, WM_SYSCOMMAND, SC_CLOSE, 0);
            return 0;
        }
        if (!splash_input(&message)) {
            int closing = message.hwnd == state->owner &&
                          (message.message == WM_CLOSE ||
                           (message.message == WM_SYSCOMMAND && (message.wParam & 0xfff0) == SC_CLOSE));
            DispatchMessageW(&message);
            if (closing) {
                return 0;
            }
        }
        if (state->closing || !IsWindow(state->owner)) {
            return 0;
        }
    }
    return !state->closing && IsWindow(state->owner);
}

static int splash_position(splash_state *state, HWND hwnd)
{
    RECT client;
    POINT origin = {0, 0};
    if (!GetClientRect(state->owner, &client) || !ClientToScreen(state->owner, &origin) ||
        client.right <= 0 || client.bottom <= 0) {
        return 0;
    }
    if (client.right != state->width || client.bottom != state->height) {
        if (!splash_surface(state, client.right, client.bottom)) {
            return 0;
        }
    }
    return SetWindowPos(hwnd, HWND_TOP, origin.x, origin.y, state->width, state->height, SWP_NOACTIVATE) != 0;
}

static void splash_show(HWND owner)
{
    splash_state state = {0};
    state.owner = owner;
    WNDCLASSW cls = {0};
    cls.hInstance = GetModuleHandleW(NULL);
    cls.lpfnWndProc = splash_proc;
    cls.lpszClassName = SPLASH_CLASS;
    cls.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    ATOM atom = RegisterClassW(&cls);
    if (!atom) {
        log_line("splash: skipped (RegisterClass failed error=%lu)", GetLastError());
        return;
    }

    /* WS_POPUP + owner: above the owner's children, outside scaling's WS_CHILD sweep.
     * Our DLL's User32/GDI imports are not the game's virtualized IAT imports. */
    HWND hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, SPLASH_CLASS, L"", WS_POPUP, 0, 0, 0, 0,
                                owner, NULL, cls.hInstance, &state);
    int ready = hwnd && splash_position(&state, hwnd) && splash_render(&state, 0);
    int quit = 0;
    int quit_code = 0;
    DWORD started = GetTickCount();
    if (ready) {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        for (;;) {
            if (!splash_messages(&state, &quit, &quit_code)) {
                break;
            }
            DWORD elapsed = GetTickCount() - started;
            if (elapsed >= SPLASH_TOTAL_MS) {
                break;
            }
            if (!splash_position(&state, hwnd) || !splash_render(&state, elapsed)) {
                state.failed = 1;
                break;
            }
            if (!RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE) ||
                state.failed) {
                state.failed = 1;
                break;
            }
            if (MsgWaitForMultipleObjectsEx(0, NULL, SPLASH_FRAME_MS, QS_ALLINPUT, MWMO_INPUTAVAILABLE) ==
                WAIT_FAILED) {
                state.failed = 1;
                break;
            }
        }
    }
    if (hwnd && IsWindow(hwnd)) {
        DestroyWindow(hwnd);
    }
    splash_release(&state);
    UnregisterClassW(SPLASH_CLASS, cls.hInstance);

    /* DirectShow polls the low bit of GetAsyncKeyState: drain keys pressed here,
     * as well as dropping queued input, before handing control to the intro. */
    for (int vk = 1; vk < 256; ++vk) {
        GetAsyncKeyState(vk);
    }
    if (quit) {
        PostQuitMessage(quit_code);
    }
    if (ready && !state.failed) {
        log_line("splash: shown client=%dx%d total_ms=%lu", state.width, state.height,
                 GetTickCount() - started);
    } else {
        log_line("splash: skipped (window or GDI failure error=%lu)", GetLastError());
    }
}

/* IDA: ECX=Game, stack=(index, parent CWnd*), ret 8, result AL.
 * Fastcall supplies dummy EDX and preserves the same two stack arguments. */
typedef char(__fastcall *splash_intro_fn)(void *, void *, int, const void *);

static char __fastcall splash_intro(void *game, void *unused, int index, const void *parent)
{
    if (!g_attempted) {
        g_attempted = 1;
        HWND owner = NULL;
        __try {
            owner = parent ? *(HWND const *)((const uint8_t *)parent + SPLASH_CWND_HWND) : NULL;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            owner = NULL;
        }
        owner = owner ? GetAncestor(owner, GA_ROOT) : NULL;
        if (owner && IsWindow(owner) && GetWindowThreadProcessId(owner, NULL) == GetCurrentThreadId()) {
            splash_show(owner);
        } else {
            log_line("splash: skipped (game window unavailable)");
        }
    }
    return ((splash_intro_fn)SPLASH_INTRO_ORIGINAL)(game, unused, index, parent);
}

/* Installed only after main.c accepts the .text SHA-256. */
void splash_apply(void)
{
    if (!SPLASH_ENABLED) {
        log_line("splash: skipped (disabled at build time)");
        return;
    }
    if (!patch_call((void *)SPLASH_INTRO_CALL, SPLASH_INTRO_BYTES, (void *)(uintptr_t)splash_intro)) {
        log_line("splash: skipped (unexpected intro call bytes or patch write failed)");
    }
}
