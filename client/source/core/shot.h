// Screenshots for remote debugging: the server can ask for one (its reply to
// a stats post carries {"cmd":"shot"}); the next frame is copied out of the
// GPU render targets and posted to /debug/shot. Costs one long frame.
#pragma once
#include <citro3d.h>

void shot_request(void);  // any thread
void shot_capture_if_requested(C3D_RenderTarget* top, C3D_RenderTarget* bottom);  // UI thread, after C3D_FrameEnd
