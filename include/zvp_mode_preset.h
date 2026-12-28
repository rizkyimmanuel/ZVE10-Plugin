#ifndef ZVP_MODE_PRESET_H
#define ZVP_MODE_PRESET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Mode Preset & Quick Video Toggle Helper:
 *   1) Auto-PP per shooting category (Still <-> Movie):
 *        - Movie -> restores last Movie PP (default PP7)
 *        - Still -> restores last Still PP (default PP OFF)
 *        - Debounced (400 ms), read-back verified, capped retries, never runs
 *          while recording, inside camera MENU/Fn, or in Playback.
 *   2) Touch HUD Pill (no zoom lever needed!):
 *        - Always shows active mode clearly (e.g. "HQ 4K 25p · PP7",
 *          "SLOW 50p · PP7", "PHOTO · PP OFF", "REC · ...").
 *        - Tap pill in Movie standby to toggle HQ (25/30p oversampled) <->
 *          SLOW (50/60p stock). Locked (read-only) while recording.
 *        - Safe on PAL: does NOT write unverified NTSC Backup bytes to PAL.
 * ========================================================================== */

#define ZVP_MODE_PRESET_DIR              "/setting/zvp"
#define ZVP_MODE_PRESET_PATH             "/setting/zvp/mode_preset.bin"
#define ZVP_MODE_PRESET_MAGIC            0x4D505231u /* "MPR1" */
#define ZVP_MODE_PRESET_VERSION          1u

#define ZVP_MODE_PRESET_DEFAULT_MOVIE_PP 7
#define ZVP_MODE_PRESET_DEFAULT_STILL_PP 0
#define ZVP_MODE_PRESET_PP_MIN           0
#define ZVP_MODE_PRESET_PP_MAX           10

#define ZVP_MODE_PRESET_DEBOUNCE_MS      400u
#define ZVP_MODE_PRESET_RETRY_MS         500u
#define ZVP_MODE_PRESET_POLL_MS          150u
#define ZVP_MODE_PRESET_MAX_RETRIES      3u

/* Pill geometry (top-left, avoids temp badge x=364..628 and bottom bar y=428..479) */
#define ZVP_MODE_PILL_X              12
#define ZVP_MODE_PILL_Y              42
#define ZVP_MODE_PILL_Y_BELOW_MINI   60
#define ZVP_MODE_PILL_W              216
#define ZVP_MODE_PILL_H              30

typedef enum zvp_mode_preset_hq {
    ZVP_MODE_PRESET_HQ_4K_150M   = 0, /* 4.9K -> 4K 8-bit 4:2:0 150M (playable in camera) */
    ZVP_MODE_PRESET_HQ_1080_150M = 1, /* 4.9K -> 1080p 8-bit 4:2:2 150M (sharpest, PC playback) */
    ZVP_MODE_PRESET_HQ_COUNT
} zvp_mode_preset_hq_t;

typedef enum zvp_mode_pill_tone {
    ZVP_MODE_PILL_TONE_PHOTO = 0, /* Neutral dark */
    ZVP_MODE_PILL_TONE_HQ    = 1, /* Green accent (HQ oversampled 25/30p) */
    ZVP_MODE_PILL_TONE_SLOW  = 2, /* Amber accent (SLOW 50/60p warning) */
    ZVP_MODE_PILL_TONE_REC   = 3, /* Red accent (locked during recording) */
    ZVP_MODE_PILL_TONE_WARN  = 4  /* Amber warning (e.g. PP mismatch / PAL manual) */
} zvp_mode_pill_tone_t;

typedef enum zvp_mode_preset_cam {
    ZVP_MODE_PRESET_CAM_UNKNOWN = 0,
    ZVP_MODE_PRESET_CAM_STILL   = 1,
    ZVP_MODE_PRESET_CAM_MOVIE   = 2
} zvp_mode_preset_cam_t;

typedef struct zvp_mode_preset_cfg {
    uint32_t magic;
    uint16_t version;
    uint8_t  auto_pp_enabled;  /* 1 = auto-switch PP on Still <-> Movie */
    uint8_t  pill_enabled;     /* 1 = show touch HUD pill in live view */
    int8_t   last_movie_pp;    /* 0=OFF, 1..10=PP1..PP10 (default 7) */
    int8_t   last_still_pp;    /* 0=OFF, 1..10=PP1..PP10 (default 0) */
    uint8_t  hq_preset;        /* zvp_mode_preset_hq_t */
    uint8_t  slow_active;      /* 0 = HQ 25/30p, 1 = SLOW 50/60p */
    uint8_t  reserved[4];
    uint32_t crc32;
} zvp_mode_preset_cfg_t;

typedef struct zvp_mode_preset_ops {
    bool (*read_shoot_flags)(bool *out_movie_mode, bool *out_recording,
                             bool *out_menu_open, bool *out_playback);
    bool (*read_pp)(int *out_pp);
    bool (*apply_pp)(int pp);
    /* Optional: returns true and fills *out_is_ntsc (true=NTSC 30/60p, false=PAL 25/50p). */
    bool (*read_tv_is_ntsc)(bool *out_is_ntsc);
    /* Optional: switches hires mode (0=OFF/stock, >0=HQ preset) and movie spec.
     * Return codes: 0=ok, -ENOTSUP=PAL Backup table not verified yet, <0=error. */
    int  (*apply_video_mode)(bool to_slow, zvp_mode_preset_hq_t hq_preset, bool is_ntsc);
    void (*log_msg)(const char *msg);
} zvp_mode_preset_ops_t;

typedef struct zvp_mode_preset_ctx {
    zvp_mode_preset_cfg_t    cfg;
    zvp_mode_preset_ops_t    ops;
    bool                    initialized;

    zvp_mode_preset_cam_t  observed_mode;
    zvp_mode_preset_cam_t  stable_mode;
    uint64_t                mode_change_ms;
    uint64_t                last_poll_ms;

    bool                    pp_available;
    int                     current_pp;      /* -1 if unknown */
    bool                    pp_switch_pending;
    int                     pp_target;
    uint8_t                 pp_retries;
    uint64_t                pp_next_try_ms;

    bool                    tv_known;
    bool                    is_ntsc;
    bool                    is_recording;
    bool                    in_camera_menu;
    bool                    in_playback;

    char                    notice_text[40];
    uint64_t                notice_until_ms;

    char                    pill_text[40];
    zvp_mode_pill_tone_t pill_tone;
    bool                    pill_dirty;
} zvp_mode_preset_ctx_t;

uint32_t zvp_mode_preset_crc32(const void *data, size_t len);
void     zvp_mode_preset_defaults(zvp_mode_preset_cfg_t *cfg);
void     zvp_mode_preset_finalize(zvp_mode_preset_cfg_t *cfg);
bool     zvp_mode_preset_validate(const zvp_mode_preset_cfg_t *cfg, size_t read_len);

void zvp_mode_preset_init(zvp_mode_preset_ctx_t *ctx, const zvp_mode_preset_ops_t *ops);
void zvp_mode_preset_load_cfg(zvp_mode_preset_ctx_t *ctx, const zvp_mode_preset_cfg_t *cfg);
void zvp_mode_preset_set_auto_pp(zvp_mode_preset_ctx_t *ctx, bool enable);
void zvp_mode_preset_set_pill_enabled(zvp_mode_preset_ctx_t *ctx, bool enable);
void zvp_mode_preset_cycle_hq_preset(zvp_mode_preset_ctx_t *ctx);

/* Periodic UI-thread tick. Returns true when pill visual state changed. */
bool zvp_mode_preset_tick(zvp_mode_preset_ctx_t *ctx, uint64_t now_ms);

/* Handles tap on the floating HUD pill. Safe no-op during recording or Still mode. */
int  zvp_mode_preset_toggle_hq_slow(zvp_mode_preset_ctx_t *ctx, uint64_t now_ms);

/* Formats clear human-readable pill label and tone. */
void zvp_mode_preset_format_pill(const zvp_mode_preset_ctx_t *ctx, uint64_t now_ms,
                                char *out_text, size_t cap,
                                zvp_mode_pill_tone_t *out_tone);

#ifdef __cplusplus
}
#endif

#endif /* ZVP_MODE_PRESET_H */
