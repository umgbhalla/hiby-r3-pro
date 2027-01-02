/* settings_keys.h - the one list of settings: name, default, lowest, highest.
 * The name is what the settings file stores, so never rename or reuse one.
 * Add at the end of a group. Values out of range are clamped on load.
 * Display settings (brightness, dim, screen off) belong to the UI, not here.
 * Owner: core-contract. */
#ifndef SETTINGS_KEYS_H
#define SETTINGS_KEYS_H

#ifdef __cplusplus
extern "C" {
#endif

/* X(enum id, file name, default, min, max) */
#define CORE_SETTINGS(X) \
    /* volume. 0..100, 0 is silent */ \
    X(CFG_VOLUME,          "volume",            15,   0, 100) \
    X(CFG_VOLUME_MAX,      "volume_max",        70,   0, 100) \
    X(CFG_VOLUME_BOOT_MAX, "volume_boot_max",   30,   0, 100) /* saved volume is cut to this at start */ \
    X(CFG_GAIN,            "gain",               0,   0,   1) /* 0 low (6 dB quieter), 1 high */ \
    X(CFG_BALANCE,         "balance",            0, -10,  10) /* below 0 makes right quieter, 1 dB steps */ \
    X(CFG_LINEOUT,         "lineout",            0,   0,   1) /* 1: 3.5 mm is a fixed line out. Cleared at start and when a plug goes in or out */ \
    X(CFG_FILTER,          "dac_filter",         2,   0,   7) /* the chip's own number, see ES9218 register 7. Stock offers 0 to 3 */ \
    /* playback */ \
    X(CFG_SHUFFLE,         "shuffle",            0,   0,   1) \
    X(CFG_REPEAT,          "repeat",             0,   0,   2) /* pl_repeat */ \
    X(CFG_GAPLESS,         "gapless",            1,   0,   1) \
    X(CFG_FADE_MS,         "fade_ms",            0,   0, 3000) /* on user skip; never between gapless tracks */ \
    X(CFG_RESUME,          "resume",             2,   0,   2) /* 0 off, 1 track, 2 track and position */ \
    X(CFG_REPLAYGAIN,      "replaygain",         0,   0,   2) /* 0 off, 1 track, 2 album */ \
    X(CFG_SPEED,           "speed",            100,  50, 200) /* percent, pitch kept */ \
    X(CFG_DSD_MODE,        "dsd_mode",           0,   0,   2) /* 0 convert to PCM, 1 DoP, 2 native */ \
    X(CFG_UNPLUG_PAUSE,    "unplug_pause",       1,   0,   1) \
    X(CFG_FOLDER_SKIP,     "folder_skip",        1,   0,   1) /* carry on into the next folder or album */ \
    /* sound shaping. Gains are 0.1 dB */ \
    X(CFG_EQ_ON,           "eq_on",              0,   0,   1) \
    X(CFG_EQ_PRESET,       "eq_preset",          0,   0,   9) /* eng_eq_presets; 0 is the user's own bands */ \
    X(CFG_EQ_B0,           "eq_31",              0, -120, 120) \
    X(CFG_EQ_B1,           "eq_62",              0, -120, 120) \
    X(CFG_EQ_B2,           "eq_125",             0, -120, 120) \
    X(CFG_EQ_B3,           "eq_250",             0, -120, 120) \
    X(CFG_EQ_B4,           "eq_500",             0, -120, 120) \
    X(CFG_EQ_B5,           "eq_1k",              0, -120, 120) \
    X(CFG_EQ_B6,           "eq_2k",              0, -120, 120) \
    X(CFG_EQ_B7,           "eq_4k",              0, -120, 120) \
    X(CFG_EQ_B8,           "eq_8k",              0, -120, 120) \
    X(CFG_EQ_B9,           "eq_16k",             0, -120, 120) \
    X(CFG_TONE_ON,         "tone_on",            0,   0,   1) /* the ten listening sliders (stock: MSEB) */ \
    X(CFG_TONE_RANGE,      "tone_range",        40,  40, 200) \
    X(CFG_TONE_0,          "tone_temperature",   0, -200, 200) \
    X(CFG_TONE_1,          "tone_deep_bass",     0, -200, 200) \
    X(CFG_TONE_2,          "tone_bass",          0, -200, 200) \
    X(CFG_TONE_3,          "tone_thickness",     0, -200, 200) \
    X(CFG_TONE_4,          "tone_vocal",         0, -200, 200) \
    X(CFG_TONE_5,          "tone_female",        0, -200, 200) \
    X(CFG_TONE_6,          "tone_sibilance_low", 0, -200, 200) \
    X(CFG_TONE_7,          "tone_sibilance_high",0, -200, 200) \
    X(CFG_TONE_8,          "tone_impulse",       0, -200, 200) \
    X(CFG_TONE_9,          "tone_air",           0, -200, 200) \
    X(CFG_WIDTH,           "stereo_width",     100,   0, 200) /* percent, 100 is unchanged, 0 is mono */ \
    X(CFG_CROSSFEED,       "crossfeed",          0,   0,   3) /* 0 off, 1 low, 2 middle, 3 high */ \
    X(CFG_DSD_GAIN,        "dsd_gain",           0,   0,   6) /* dB, for DSD that goes out as PCM */ \
    X(CFG_HEADPHONE_EQ,    "headphone_eq",       0,   0, 0x7fffffff) /* pl_eq_file.id, 0 is off */ \
    /* connections */ \
    X(CFG_USB_MODE,        "usb_mode",           0,   0,   2) /* svc_usb_mode offered when plugged in */ \
    X(CFG_BT_ON,           "bt_on",              0,   0,   1) \
    X(CFG_BT_CODEC,        "bt_codec",           0,   0,   4) /* svc_bt_codec */ \
    X(CFG_WIFI_ON,         "wifi_on",            0,   0,   1) \
    X(CFG_AIRPLAY_ON,      "airplay_on",         0,   0,   1) \
    X(CFG_DLNA_ON,         "dlna_on",            0,   0,   1) \
    /* library */ \
    X(CFG_SCAN_AUTO,       "scan_auto",          1,   0,   1) /* rescan when the card has changed */ \
    X(CFG_SORT_SONGS,      "sort_songs",         0,   0,   3) /* lib_sort */ \
    /* power and keys */ \
    X(CFG_IDLE_OFF_MIN,    "idle_off_min",       5,   0, 120) /* power off when idle; 0 never */ \
    X(CFG_SLEEP_MIN,       "sleep_min",         30,   1, 180) /* last length used for the sleep timer */ \
    X(CFG_CHARGE_SLOW,     "charge_slow",        0,   0,   1) /* no effect until device check P3 passes */ \
    X(CFG_LED,             "led",                1,   0,   1) \
    X(CFG_KEYS_SCREEN_OFF, "keys_screen_off",    1,   0,   1) /* transport keys work with the screen off */ \
    X(CFG_HEADSET_KEYS,    "headset_keys",       1,   0,   1) \
    X(CFG_CLOCK_24H,       "clock_24h",          1,   0,   1) \
    X(CFG_TZ_MIN,          "tz_minutes",         0, -720, 840)

typedef enum cfg_id {
#define CORE_SETTING_ID(id, name, def, lo, hi) id,
    CORE_SETTINGS(CORE_SETTING_ID)
#undef CORE_SETTING_ID
    CFG_COUNT
} cfg_id;

#define CFG_EQ_BANDS    10
#define CFG_TONE_BANDS  10

#ifdef __cplusplus
}
#endif
#endif
