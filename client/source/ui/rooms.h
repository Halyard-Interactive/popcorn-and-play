// The room you watch in: a place rendered by tools/brand/make_rooms.py, with a screen in it. It's behind
// everything: the title (the whole room, from your seat), the lists (straight before its screen), the
// cards (far out of focus) and the bottom screen (its table).
//
// Each view comes as two pictures: the room by its own lights, and what the screen's light adds. The
// second is added like light, in the colours of whatever is on the screen, and flickers a little as a
// film does.
#pragma once
#include <citro2d.h>
#include <stdbool.h>

typedef struct {
    const char* id;     // its files in romfs:/rooms, and how it's saved
    const char* name;
    const char* about;  // a few words for the picker
    short x, y, w, h;   // its screen on the title
} RoomDef;

extern const RoomDef ROOMS[];
extern const int ROOM_COUNT;

// The screen in the lists' view, the same in every room: a video's picture fits it exactly.
#define TV_X 72
#define TV_Y 12
#define TV_W 256
#define TV_H 144

int room_find(const char* id);  // -1: there is no such room
void rooms_init(int room);      // loads what the title needs; the rest comes in behind it
void rooms_exit(void);
void room_show(int room);       // loads another and changes to it once it's all there
int room_shown(void);
bool room_changing(void);
void rooms_frame(float dt);     // once a frame, after C3D_FrameBegin

// The light of the screen goes over to this colour (a picture's four: see ui/tex.h), or to a soft
// blue-white when there's no picture.
void room_light(const u32 pal[4]);

// The title: its own lights at `lamps`, the screen's at `screen` (0..1). `picture` draws what's on.
void room_draw_title(float lamps, float screen, void (*picture)(float x, float y, float w, float h));
void room_draw_set(void (*picture)(void));  // the lists' view
// Parts of the soft view (top screen) and the table (bottom screen): alpha a0 at the top to a1 at the bottom.
void room_draw_soft(float x, float y, float w, float h, float a0, float a1);
void room_draw_table(float x, float y, float w, float h, float a0, float a1);
