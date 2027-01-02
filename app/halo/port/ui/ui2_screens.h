// ui2_screens.h — screen-module API for the UI2 app (round 8, claude #711).
//
// The app shell (ui2_app.*) owns state snapshots, events, navigation, bar, gestures,
// transitions, kept pages and overlays. Screen groups (home, library, settings,
// nowplaying, misc) are separate modules that draw into the current Halo band and
// handle their own page touches. A module implements its group entry points:
//
//   const Ui2ScreenOps *ui2_group_<group>_ops(int screen);
//   void ui2_group_<group>_tick(Ui2App &app, float dt);
//   int  ui2_group_<group>_test_state(Ui2App &app, const char *name);
//
// They may simply be implemented as strong functions in the module's .cpp; weak
// fallbacks in ui2_app.cpp keep the build linked until each module lands.
#pragma once

#include <Halo.h>
#include <stdint.h>
#include <stddef.h>

#include "halo_ui_data.h"
#include "halo_diagnostics.h"
#include "ui2_draw.h"

struct Ui2App;
struct Ui2Page;

// ---------------------------------------------------------------------------
// Screen IDs
// ---------------------------------------------------------------------------
// 0..37 are the 38 catalogue screens, in the same order and with the same names as
// halo_music_ui.cpp so the existing hosttest catalogue contract carries over.
// IDs from UI2_SCR_COUNT on are internal screens (album page, charging, empty
// states, lock). ui2_app_screen_current() returns -1 for those, while
// ui2_app_page_current() returns the internal id.
enum Ui2ScreenId {
  UI2_SCR_HOME = 0,
  UI2_SCR_MUSIC_MENU = 1,
  UI2_SCR_ARTISTS = 2,
  UI2_SCR_ALBUMS = 3,
  UI2_SCR_ALBUM_ARTISTS = 4,
  UI2_SCR_SONGS = 5,
  UI2_SCR_GENRES = 6,
  UI2_SCR_FOLDERS = 7,
  UI2_SCR_FOLDER = 8,
  UI2_SCR_FOLDER_SONGS = 9,
  UI2_SCR_PLAYLISTS = 10,
  UI2_SCR_PLAYLIST_SONGS = 11,
  UI2_SCR_FAVOURITES = 12,
  UI2_SCR_RECENT = 13,
  UI2_SCR_SEARCH = 14,
  UI2_SCR_SEARCH_RESULTS = 15,
  UI2_SCR_QUEUE = 16,
  UI2_SCR_NOW_PLAYING = 17,
  UI2_SCR_SETTINGS = 18,
  UI2_SCR_EQ = 19,
  UI2_SCR_DSD = 20,
  UI2_SCR_GAIN = 21,
  UI2_SCR_FILTER = 22,
  UI2_SCR_BALANCE = 23,
  UI2_SCR_VOLUME_MAX = 24,
  UI2_SCR_GAPLESS = 25,
  UI2_SCR_REPLAYGAIN = 26,
  UI2_SCR_SHUFFLE = 27,
  UI2_SCR_REPEAT = 28,
  UI2_SCR_USB = 29,
  UI2_SCR_BT = 30,
  UI2_SCR_WIFI = 31,
  UI2_SCR_SLEEP = 32,
  UI2_SCR_LANGUAGE = 33,
  UI2_SCR_STORAGE = 34,
  UI2_SCR_RESCAN = 35,
  UI2_SCR_ABOUT = 36,
  UI2_SCR_DIAG = 37,
  UI2_SCR_COUNT = 38,       // end of the catalogue

  // Internal screens (not in the catalogue).
  UI2_SCR_ALBUM_PAGE = UI2_SCR_COUNT,
  UI2_SCR_CHARGING,
  UI2_SCR_BATTERY_EMPTY,
  UI2_SCR_EMPTY_LIBRARY,
  UI2_SCR_EMPTY_SCANNING,
  UI2_SCR_EMPTY_NO_CARD,
  UI2_SCR_LOCK,
  UI2_SCR_TIME,          // date/time wheel page, owned by the settings group
  UI2_SCR_WALLPAPER,     // the six wallpapers, ui3_wallpage.cpp
  UI2_SCR_WALL_PREVIEW,  // one of them on the whole screen with Cancel and Set; Ui2Launch: mode = kind, arg = colour
  UI2_SCR_CLOCK_FACE,    // clock face chooser, ui3_clock.cpp
  UI2_SCR_MAX
};

enum Ui2ScreenGroup {
  UI2_GROUP_NONE = 0,
  UI2_GROUP_HOME,
  UI2_GROUP_LIBRARY,
  UI2_GROUP_SETTINGS,
  UI2_GROUP_NOWPLAYING,
  UI2_GROUP_MISC
};

// Bar drawing / touch flags (app.cpp table; page.title supplies the title).
enum Ui2BarFlags {
  UI2_BARF_DARK = 1u << 0,       // dark bar pictures/text
  UI2_BARF_NO_FILL = 1u << 1,    // no bar picture (Home, charging)
  UI2_BARF_NO_BACK = 1u << 2,    // no back sign and no back touch
  UI2_BARF_TIME_CENTER = 1u << 3,// centred clock instead of a title
  UI2_BARF_NONE = 1u << 4,       // no bar at all (lock, battery empty)
  UI2_BARF_NO_PLAY = 1u << 5,    // hide play sign on this page (empty pages)
  UI2_BARF_NO_BT = 1u << 6       // hide Bluetooth sign on this page
};

// ---------------------------------------------------------------------------
// Per-page launch parameters and generic list helper
// ---------------------------------------------------------------------------
struct Ui2Launch {
  int mode = 0;                 // module-defined variant (e.g. NP controls/lyrics)
  int arg = 0;                  // module-defined argument (setting id, row, ...)
  uint32_t id = 0;              // item id (album/playlist/folder/...)
  uint32_t art = 0;             // art id for covers, 0 none
  hui_lib_kind kind = HUI_LIB_SONGS;
  hui_lib_kind parent_kind = HUI_LIB_SONGS;
  uint32_t parent = 0;
  char title[64] = {0};         // bar title override ("" -> default screen title)
  char subtitle[64] = {0};
  char search[64] = {0};
  hui_query query{};
  bool has_query = false;
};

// Convenience list state for modules that show a query result. Handles late
// answers (HUI_EV_LIST / HUI_EV_LIBRARY) generically in the app shell:
// ui2_app handles events for every stack page whose list.handle matches and
// reopens lists on HUI_EV_LIBRARY. Use ui2_list_* helpers in ui2_app.h.
struct Ui2List {
  hui_query query{};
  uint32_t handle = 0;
  bool open = false;
  bool answered = false;
  int error = 0;                // negative HUI_ERR_*
  int count = 0;
  HaloList list{};
  bool list_ready = false;
  int row_h = 64;
  int top_y = 32;
};

// ---------------------------------------------------------------------------
// Per-page state (one per navigation stack entry)
// ---------------------------------------------------------------------------
struct Ui2Page {
  int screen = -1;
  int group = UI2_GROUP_NONE;
  Ui2Launch launch;
  char title[64] = {0};

  Ui2List list;                 // optional generic query list
  HaloPager pager;              // Home (and any pager)
  float pager_grab_off = 0.0f;
  float pager_grab_x = 0.0f;
  bool pager_regrab = false;
  bool pager_frozen = false;

  int pressed_row = -1;
  bool arm_back = false;
  bool arm_status = false;
  bool long_back_fired = false;

  bool rail_active = false;
  int rail_row = -1;
  char rail_char = 'A';

  bool slider_drag = false;
  int slider_row = -1;
  float slider_frac = 0.0f;

  // Module-private state. Zeroed before enter(); modules cast with ui2_priv<T>().
  alignas(16) uint8_t priv[1024] = {};
  bool priv_used = false;
};

template <typename T>
inline T *ui2_priv(Ui2Page &p) {
  static_assert(sizeof(T) <= sizeof(p.priv), "Ui2Page::priv is 1024 bytes; keep screen state smaller");
  static_assert(alignof(T) <= alignof(decltype(p.priv)), "Ui2Page::priv alignment");
  p.priv_used = true;
  return reinterpret_cast<T *>(p.priv);
}

// ---------------------------------------------------------------------------
// Screen ops
// ---------------------------------------------------------------------------
// draw() is called inside Halo draw() for the current band; draw content only
// (the app draws the system bar and overlays on top). Coordinates are 360x480
// screen pixels. Touches starting in the top 44 px belong to the app bar; modules
// should ignore press/tap when halo_finger.y0 < 44 for row hits.
struct Ui2ScreenOps {
  void (*enter)(Ui2App &app, Ui2Page &page) = nullptr;
  void (*update)(Ui2App &app, Ui2Page &page, float dt) = nullptr;
  void (*draw)(Ui2App &app, Ui2Page &page) = nullptr;
  void (*leave)(Ui2App &app, Ui2Page &page) = nullptr;
  void (*key)(Ui2App &app, Ui2Page &page, uint8_t mask) = nullptr;
  void (*event)(Ui2App &app, Ui2Page &page, const hui_event &ev) = nullptr;
  // Return true when the bar title tap was consumed (e.g. scroll to top).
  bool (*bar_tap)(Ui2App &app, Ui2Page &page) = nullptr;
  // Return true while a sub-overlay wants to keep the app back gesture.
  bool (*back_blocked)(Ui2App &app, Ui2Page &page) = nullptr;
};

// Group entry points (implemented by modules; weak fallbacks in ui2_app.cpp).
const Ui2ScreenOps *ui2_group_home_ops(int screen);
const Ui2ScreenOps *ui2_group_library_ops(int screen);
const Ui2ScreenOps *ui2_group_settings_ops(int screen);
const Ui2ScreenOps *ui2_group_nowplaying_ops(int screen);
const Ui2ScreenOps *ui2_group_misc_ops(int screen);

void ui2_group_home_tick(Ui2App &app, float dt);
void ui2_group_library_tick(Ui2App &app, float dt);
void ui2_group_settings_tick(Ui2App &app, float dt);
void ui2_group_nowplaying_tick(Ui2App &app, float dt);
void ui2_group_misc_tick(Ui2App &app, float dt);

// Named test states owned by a module. Return 0 when handled, negative unknown.
int ui2_group_home_test_state(Ui2App &app, const char *name);
int ui2_group_library_test_state(Ui2App &app, const char *name);
int ui2_group_settings_test_state(Ui2App &app, const char *name);
int ui2_group_nowplaying_test_state(Ui2App &app, const char *name);
int ui2_group_misc_test_state(Ui2App &app, const char *name);

// Helpers modules may call (declared here so ui2_screens.h stays standalone).
const Ui2ScreenOps *ui2_fallback_ops(int screen);
