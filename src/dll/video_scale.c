#include <windows.h>
#include <objbase.h>
#include <control.h>
#include <stdint.h>
#include <string.h>
#include "video_scale.h"
#include "d3d11_out.h"
#include "patch.h"
#include "log.h"

/* Movie_RunGraph: call [ebx+9Ch], IVideoWindow::SetWindowPosition. */
#define VIDEO_POSITION_CALL 0x462559
#define VIDEO_EVENT_CALL    0x462675
#define VIDEO_SKIP_CALL     0x4626b3
#define VIDEO_BASE_WIDTH    640
#define VIDEO_BASE_HEIGHT   480

/* Developer-only test keys [video] test_index / test_campaign_end: force a video
 * before a mission or the campaign ending after any win. Off in release builds:
 * set to 1 locally to test endings/credits without playing the campaign. */
#define VIDEO_DEBUG_KEYS 0

/* Calls in sub_42C850, mission selection, and the results screen only. */
#define VIDEO_PLAY_CALL      0x42cbcd
#define VIDEO_PLAY_ORIGINAL  0x462170
#define VIDEO_START_CALL     0x448b65
#define VIDEO_START_ORIGINAL 0x44ba30
#define VIDEO_END_CALL       0x48e99c
#define CAMPAIGN_WON_OFFSET  35
#define CAMPAIGN_SIDE_OFFSET 36
#define CWND_HWND_OFFSET     32

static const uint8_t VIDEO_PLAY_BYTES[] = {0xe8, 0x9e, 0x55, 0x03, 0x00};
#if VIDEO_DEBUG_KEYS
static const uint8_t VIDEO_START_BYTES[] = {0xe8, 0xc6, 0x2e, 0x00, 0x00};
static const uint8_t VIDEO_END_BYTES[] = {0xe8, 0xdf, 0xd2, 0xfb, 0xff};
static int g_test_index = -1;
#endif
/* Basenames from the 42-case switch; unique even across the two CD roots. */
static const char *const VIDEO_FILES[] = {
    "intro.avi",         "credits.avi",    "a_Guns.avi",        "a_Fjords.avi",       "a_Discovery.avi",
    "a_Midnight.avi",    "a_Natives.avi",  "a_Mutiny.avi",      "a_Harbor.avi",       "a_Flyby.avi",
    "a_Ice.avi",         "a_Falling.avi",  "a_Voyage.avi",      "a_Storm.avi",        "a_ending.avi",
    "d_PressGang.avi",   "d_Quarters.avi", "d_Tools.avi",       "d_Blockade.avi",     "d_Exploding.avi",
    "d_Heated.avi",      "d_Fireship.avi", "d_Morale.avi",      "d_Rake.avi",         "d_Boarding.avi",
    "d_Surrender.avi",   "d_Line.avi",     "d_Ending.avi",      "np_Sail.avi",        "np_Night.avi",
    "np_Shark.avi",      "np_Ghost.avi",   "np_PirateCove.avi", "np_Retribution.avi", "np_Ending.avi",
    "sp_JollyRoger.avi", "sp_Cutting.avi", "sp_Mermaid.avi",    "sp_Ramming.avi",     "sp_Chase.avi",
    "sp_Plank.avi",      "sp_Ending.avi"};

static const uint8_t VIDEO_POSITION_BYTES[] = {0xff, 0x93, 0x9c, 0x00, 0x00, 0x00};
static const uint8_t VIDEO_EVENT_BYTES[] = {0x8b, 0x4c, 0x24, 0x38, 0x33, 0xdb};
static const uint8_t VIDEO_SKIP_BYTES[] = {0xff, 0x15, 0xd8, 0x07, 0x4a, 0x00};
static int g_enabled;
static int g_event_enabled;
static int g_esc_skip;
static LONG g_end_code;
static LONG g_last_event;
static unsigned long g_end_timeouts;
static int g_used_remembered;
static int g_reported;
/* MovieWnd is the window title (class is MFC's default), so track the owner HWND. */
static HWND volatile g_movie;

/* thiscall via fastcall: ECX=this, EDX unused; CString*, CWnd*, int on stack.
 * Both wrapper and original pop 12 bytes; AL is the original result. */
typedef char(__fastcall *movie_play_fn)(void *, void *, const char *const *, const void *, int);

static char __fastcall video_play(void *movie, void *unused, const char *const *file, const void *parent,
                                  int flags)
{
    const char *name = strrchr(*file, '\\');
    name = name ? name + 1 : *file;
    int index = -1;
    for (int i = 0; i < (int)(sizeof(VIDEO_FILES) / sizeof(VIDEO_FILES[0])); ++i) {
        if (_stricmp(name, VIDEO_FILES[i]) == 0) {
            index = i;
            break;
        }
    }
    HWND hwnd = parent ? *(HWND const *)((const uint8_t *)parent + CWND_HWND_OFFSET) : NULL;
    log_line("video_play: index=%d file=%s parent=%p", index, *file, (void *)hwnd);
    return ((movie_play_fn)VIDEO_PLAY_ORIGINAL)(movie, unused, file, parent, flags);
}

#if VIDEO_DEBUG_KEYS
/* cdecl: caller pops 12 bytes; original returns its boolean in AL. */
typedef char(__cdecl *mission_video_fn)(int *, int, int);

static char __cdecl video_mission_index(int *out, int side, int mission)
{
    if (g_test_index >= 0) {
        *out = g_test_index;
        return 1;
    }
    return ((mission_video_fn)VIDEO_START_ORIGINAL)(out, side, mission);
}

/* thiscall via fastcall: ECX=campaign, EDX unused, [ESP+4]=out; ret 4.
 * Only read campaign fields; the sole write is the caller's local video index. */
static char __fastcall video_campaign_end(const uint8_t *campaign, void *unused, int *out)
{
    (void)unused;
    if (!campaign[CAMPAIGN_WON_OFFSET]) {
        return 0;
    }
    unsigned side = *(const unsigned *)(campaign + CAMPAIGN_SIDE_OFFSET);
    static const int endings[] = {14, 27, 34, 41};
    if (side >= sizeof(endings) / sizeof(endings[0])) {
        return 0;
    }
    *out = endings[side];
    return 1;
}
#endif

static void video_reset(void)
{
    g_end_code = 0;
    g_last_event = 0;
    g_end_timeouts = 0;
    g_used_remembered = 0;
    g_reported = 0;
}

static void video_report(void)
{
    if (g_event_enabled && !g_reported) {
        log_line("video_end: last_event=%ld remembered=%d timeouts_after_completion=%lu", g_last_event,
                 g_used_remembered, g_end_timeouts);
        g_reported = 1;
    }
}

static LONG __stdcall video_event(HRESULT hr, LONG code)
{
    if (hr == S_OK) {
        g_last_event = code;
        if (code >= 1 && code <= 3) {
            g_end_code = code;
        }
    } else if (hr == E_ABORT && g_end_code) {
        ++g_end_timeouts;
        g_used_remembered = code != g_end_code;
        code = g_end_code;
        video_report();
    }
    return code;
}

/* GetEvent already popped its five stdcall arguments. CALL adds only a return
 * address: caller [esp+38h] is [esp+3Ch] here. Preserve EAX/EDX; ECX is the
 * effective event code, EBX = 0, ESP unchanged on return. The following CMP
 * overwrites flags. The C helper preserves EBX/ESI/EDI/EBP. */
// clang-format off
static __declspec(naked) void video_event_stub(void)
{
    __asm {
        mov ecx, [esp+3ch]
        push edx
        push eax
        push ecx
        push eax
        call video_event
        mov ecx, eax
        pop eax
        pop edx
        mov [esp+3ch], ecx
        xor ebx, ebx
        ret
    }
}

// clang-format on

static SHORT __stdcall video_skip_key(int vk)
{
    SHORT keys = GetAsyncKeyState(vk);
    if (g_esc_skip) {
        keys = (SHORT)(keys | GetAsyncKeyState(VK_ESCAPE));
    }
    if (keys & 1) {
        video_report();
    }
    return keys;
}

int video_scale_owns(HWND hwnd)
{
    return g_enabled && hwnd && hwnd == g_movie;
}

/* MovieWnd is created without WS_VISIBLE and destroyed right after playback
 * (0x42C850 -> 0x462160 DestroyWindow), so existence marks an active video. */
int video_scale_active(void)
{
    HWND movie = g_movie;
    if (!movie || !IsWindow(movie)) {
        g_movie = NULL;
        return 0;
    }
    return 1;
}

static int output_client(HWND owner, RECT *client)
{
    HWND parent = GetParent(owner);
    return parent && GetClientRect(parent, client) && client->right > 0 && client->bottom > 0 &&
           (client->right > VIDEO_BASE_WIDTH || client->bottom > VIDEO_BASE_HEIGHT);
}

static int prepare_owner(HWND owner, const RECT *client)
{
    if (!SetWindowPos(owner, NULL, 0, 0, client->right, client->bottom, SWP_NOZORDER | SWP_NOACTIVATE)) {
        return 0;
    }
    HDC dc = GetDC(owner);
    if (dc) {
        FillRect(dc, client, (HBRUSH)GetStockObject(BLACK_BRUSH));
        ReleaseDC(owner, dc);
    }
    return 1;
}

static LONG round_pixel(float value)
{
    return (LONG)(value < 0.0f ? value - 0.5f : value + 0.5f);
}

static void scale_rect(const RECT *client, const LONG original[4], LONG scaled[4])
{
    float sx = (float)client->right / VIDEO_BASE_WIDTH;
    float sy = (float)client->bottom / VIDEO_BASE_HEIGHT;
    float scale = sx < sy ? sx : sy;
    float ox = ((float)client->right - VIDEO_BASE_WIDTH * scale) * 0.5f;
    float oy = ((float)client->bottom - VIDEO_BASE_HEIGHT * scale) * 0.5f;
    scaled[0] = round_pixel(ox + (float)original[0] * scale);
    scaled[1] = round_pixel(oy + (float)original[1] * scale);
    scaled[2] = round_pixel((float)original[2] * scale);
    scaled[3] = round_pixel((float)original[3] * scale);
}

/* Entry: this, left, top, width, height on stack. stdcall preserves EBX/ESI/EDI/EBP,
 * pops 20 argument bytes and returns the real HRESULT in EAX. One call per video. */
static HRESULT __stdcall video_set_position(IVideoWindow *video, LONG left, LONG top, LONG width, LONG height)
{
    video_reset();
    LONG original[4] = {left, top, width, height};
    LONG scaled[4] = {left, top, width, height};
    RECT client = {0};
    OAHWND handle = 0;
    g_movie = SUCCEEDED(video->lpVtbl->get_Owner(video, &handle)) ? (HWND)(LONG_PTR)handle : NULL;
    if (g_movie && IsWindow(g_movie)) {
        /* The movie loop drops our WM_TIMER; hide on the game thread before playback. */
        d3d11_out_hide_for_video();
    }
    if (g_enabled && g_movie && output_client(g_movie, &client) && prepare_owner(g_movie, &client)) {
        scale_rect(&client, original, scaled);
    }

    HRESULT hr = video->lpVtbl->SetWindowPosition(video, scaled[0], scaled[1], scaled[2], scaled[3]);
    log_line("video_scale: original=(%ld,%ld,%ld,%ld) client=%ldx%ld scaled=(%ld,%ld,%ld,%ld) "
             "hr=0x%08lx",
             left, top, width, height, client.right, client.bottom, scaled[0], scaled[1], scaled[2],
             scaled[3], (unsigned long)hr);
    return hr;
}

static int video_patch_call(uintptr_t site, const uint8_t expected[6], uintptr_t target)
{
    uint8_t bytes[6] = {0xe8, 0, 0, 0, 0, 0x90};
    uint32_t rel = (uint32_t)target - (uint32_t)site - 5;
    memcpy(bytes + 1, &rel, sizeof(rel));
    int ok = patch_write((void *)site, expected, bytes, sizeof(bytes));
    log_line("video: patch 0x%06lx %s", (unsigned long)site,
             ok ? "ok" : "skipped (unexpected bytes or patch write failed)");
    return ok;
}

static void video_patch_near_call(uintptr_t site, const uint8_t expected[5], uintptr_t target)
{
    int ok = patch_call((void *)site, expected, (void *)target);
    log_line("video: patch 0x%06lx %s", (unsigned long)site,
             ok ? "ok" : "skipped (unexpected bytes or patch write failed)");
}

/* Called only after main.c accepts the original or CD-patched .text SHA-256. */
void video_scale_apply(int enabled, int end_fix, int esc_skip, int test_index, int test_campaign_end)
{
#if VIDEO_DEBUG_KEYS
    g_test_index =
        test_index >= 0 && test_index < (int)(sizeof(VIDEO_FILES) / sizeof(VIDEO_FILES[0])) ? test_index : -1;
    log_line("video_debug: test_index=%d effective=%d test_campaign_end=%d", test_index, g_test_index,
             test_campaign_end != 0);
    if (g_test_index >= 0) {
        video_patch_near_call(VIDEO_START_CALL, VIDEO_START_BYTES, (uintptr_t)video_mission_index);
    }
    if (test_campaign_end) {
        video_patch_near_call(VIDEO_END_CALL, VIDEO_END_BYTES, (uintptr_t)video_campaign_end);
    }
#else
    /* Release build: test keys are ignored (see VIDEO_DEBUG_KEYS). */
    (void)test_index;
    (void)test_campaign_end;
#endif
    int position = 0;
    if (enabled || end_fix) {
        position = video_patch_call(VIDEO_POSITION_CALL, VIDEO_POSITION_BYTES, (uintptr_t)video_set_position);
    }
    g_enabled = enabled && position;
    if (position) {
        video_patch_near_call(VIDEO_PLAY_CALL, VIDEO_PLAY_BYTES, (uintptr_t)video_play);
    }
    log_line("video_scale: %s placement", g_enabled ? "scaled" : "original");

    /* A per-video reset is required even with scaling disabled. */
    if (end_fix && position) {
        g_event_enabled = video_patch_call(VIDEO_EVENT_CALL, VIDEO_EVENT_BYTES, (uintptr_t)video_event_stub);
    } else if (end_fix) {
        log_line("video_end: skipped (per-video reset unavailable)");
    }
    /* Also observe Space skips for the per-video summary when Esc is disabled. */
    if (esc_skip || g_event_enabled) {
        g_esc_skip = esc_skip != 0;
        video_patch_call(VIDEO_SKIP_CALL, VIDEO_SKIP_BYTES, (uintptr_t)video_skip_key);
    }
}
