// Where a slow UI frame spent its time. Code on the UI thread drops named marks; the time since the
// previous mark is charged to the new one. When a frame overruns, its biggest parts are logged
// ("slow frame parts: details 1650 ms, uploads 12 ms"), so a hitch on the console can be traced
// from the server's log.
#pragma once

void prof_frame_begin(void);
// The last mark dropped (where the UI thread is now, or was when it stopped).
const char* prof_last(void);
void prof_mark(const char* what);  // `what` must be a string literal (only the pointer is kept)
// Log the frame's biggest parts if it took longer than min_ms.
void prof_report_if_slow(float min_ms);
