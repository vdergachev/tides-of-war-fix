#ifndef TOW_VIDEO_SCALE_H
#define TOW_VIDEO_SCALE_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

void video_scale_apply(int enabled, int end_fix, int esc_skip, int test_index, int test_campaign_end);
int video_scale_owns(HWND hwnd);
int video_scale_active(void);

#ifdef __cplusplus
}
#endif

#endif
