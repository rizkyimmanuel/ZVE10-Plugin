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
#define ZVP_MODE_EXP_PATH                "/setting/zvp/mode_exp.bin"
#define ZVP_MODE_PRESET_MAGIC            0x4D505231u /* "MPR1" */
#define ZVP_MODE_PRESET_VERSION          1u
#define ZVP_MODE_EXP_MAGIC               0x4D455831u /* "MEX1" */
#define ZVP_MODE_EXP_VERSION             1u

#define ZVP_MODE_PRESET_DEFAULT_MOVIE_PP 7
#define ZVP_MODE_PRESET_DEFAULT_STILL_PP 0
#define ZVP_MODE_PRESET_PP_MIN           0
#define ZVP_MODE_PRESET_PP_MAX           10

#define ZVP_MODE_PRESET_DEBOUNCE_MS      250u
#define ZVP_MODE_PRESET_RETRY_MS         300u
#define ZVP_MODE_PRESET_POLL_MS          250u
#define ZVP_MODE_PRESET_MOVIE_POLL_MS    1500u
#define ZVP_EXP_PROBE_POLL_MS            1000u
#define ZVP_EXP_BURST_SETTLE_MS          420u
#define ZVP_EXP_ISO_SETTLE_MS            250u
#define ZVP_EXP_WAIT_PP_MAX_MS           3500u
#define ZVP_EXP_MAX_BURST_STEPS          16
#define ZVP_EXP_MAX_TRIM_ROUNDS          2u
#define ZVP_EXP_MAX_ISO_RETRIES          2u
#define ZVP_EXP_DEFAULT_AP_DIR           1   /* Verified FW 2.02: +1 raises F# */
#define ZVP_EXP_DEFAULT_SS_DIR           (-1) /* Verified FW 2.02: -1 lengthens shutter */
#define ZVP_EXP_MODE_MANUAL              4
#define ZVP_MODE_PRESET_MAX_RETRIES      3u

/* Pill geometry (compact top-left badge; avoids temp badge and bottom bar) */
#define ZVP_MODE_PILL_X              12
#define ZVP_MODE_PILL_Y              40
#define ZVP_MODE_PILL_Y_BELOW_MINI   58
#define ZVP_MODE_PILL_W              138
#define ZVP_MODE_PILL_H              22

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

typedef struct zvp_mode_preset_movie_info {
    bool    valid;
    bool    is_4k;         /* true=4K (sz==4), false=HD/1080p (sz==0) */
    bool    hires_active;  /* true when RAM hires oversampling/high-bitrate is ON */
    uint8_t hires_mode;    /* zvp_hires_mode_t raw value */
    uint8_t fps_num;       /* 0=unknown, else 24/25/30/50/60/100/120 */
    uint8_t raw_sz;        /* 0x01070CA0 */
    uint8_t raw_fmt;       /* 0x01070087 */
    uint8_t raw_sp52;      /* 0x01071452 */
    uint8_t raw_fps_pri;   /* 4K: 0x01071459, HD: 0x01071469 */
    uint8_t raw_fps_sec;   /* 4K: 0x01070CD9, HD: 0x01071468 */
    uint8_t raw_rec_spec;  /* 4K: 0x01071454, HD: 0x01071455 */
} zvp_mode_preset_movie_info_t;

typedef struct zvp_exp_slot {
    uint8_t valid;
    uint8_t reserved[3];
    int32_t ap_x100;     /* F-number * 100 (e.g. 200 = F2.0) */
    int32_t ss_num;      /* Shutter numerator (e.g. 1) */
    int32_t ss_den;      /* Shutter denominator (e.g. 100) */
    int32_t iso_idx;     /* info=0x48 key=0x1f4 (11=100, 18=500, 22=1250) */
} zvp_exp_slot_t;

typedef struct zvp_mode_exp_cfg {
    uint32_t       magic;
    uint16_t       version;
    uint8_t        enabled;        /* default 0 (OFF) */
    uint8_t        reserved;
    int8_t         ap_step_dir;    /* 0=unlearned, +1/-1: sign of delta that raises F# */
    int8_t         ss_step_dir;    /* 0=unlearned, +1/-1: sign of delta that lengthens shutter */
    uint8_t        pad[2];
    zvp_exp_slot_t still;
    zvp_exp_slot_t movie;
    uint32_t       crc32;
} zvp_mode_exp_cfg_t;

typedef enum zvp_exp_restore_phase {
    ZVP_EXP_IDLE         = 0,
    ZVP_EXP_DEBOUNCE     = 1,
    ZVP_EXP_SETTLE_BURST = 2,
    ZVP_EXP_WAIT_ISO     = 3
} zvp_exp_restore_phase_t;

typedef struct zvp_exp_telemetry {
    int32_t  exp_mode;    /* CmnViewModelWrpCameraExposureMode (0=unavail, 4=M) */
    uint32_t ap_mask;     /* bits 0..4: 0x1b5, 0x1b6, 0x1b7, 0x2f0, 0x2f1 */
    int32_t  ap_vals[5];
    uint32_t ss_mask;     /* bits 0..5: 0x1b8..0x1bd */
    int32_t  ss_vals[6];
    uint32_t iso_mask;    /* bits 0..5: 0x1f2..0x1f6, 0x428 */
    int32_t  iso_vals[6];
    uint8_t  iso_49_ok;
    uint8_t  iso_4a_ok;
    uint8_t  bk_mask;     /* bit0: 0x010708c4, bit1: 0x01070b2a */
    uint8_t  lens_mask;   /* bit0: 0x60/0x2b2, bit1: 0x6c/0x2ee, bit2: 0xb5/0x4b5 */
    int32_t  iso_49;      /* info 0x49 key 0x216 */
    int32_t  iso_4a;      /* info 0x4a key 0x275 */
    int32_t  bk_8c4;
    int32_t  bk_b2a;
    int32_t  lens_id;
    int32_t  lens_type;
    int32_t  lens_ring;
} zvp_exp_telemetry_t;

typedef struct zvp_mode_preset_ops {
    bool (*read_shoot_flags)(bool *out_movie_mode, bool *out_recording,
                             bool *out_menu_open, bool *out_playback);
    bool (*read_pp)(int *out_pp);
    bool (*apply_pp)(int pp);
    /* Optional: returns true and fills *out_is_ntsc (true=NTSC 30/60p, false=PAL 25/50p). */
    bool (*read_tv_is_ntsc)(bool *out_is_ntsc);
    /* Optional: reads REAL camera movie resolution/fps/hires state (zero writes). */
    bool (*read_movie_info)(zvp_mode_preset_movie_info_t *out_info);
    /* Optional: read-only exposure + lens ID telemetry snapshot (zero writes). */
    bool (*read_exp)(zvp_exp_telemetry_t *out_exp);
    /* Optional: exposure write helpers (called only when Auto Exp is ON in M standby). */
    bool (*apply_iso)(int iso_idx);
    bool (*step_ap)(int delta);
    bool (*step_ss)(int delta);
    void (*save_exp_cfg)(void);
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

    zvp_mode_preset_movie_info_t movie_info;
    uint64_t                last_movie_poll_ms;
    uint32_t                last_movie_sig;
    bool                    movie_sig_logged;

    zvp_exp_telemetry_t     exp_last;
    uint64_t                last_exp_poll_ms;
    bool                    exp_logged;
    bool                    lens_logged;
    int32_t                 last_lens_id;
    int32_t                 last_lens_type;
    int32_t                 last_lens_ring;
    uint8_t                 last_lens_mask;

    zvp_mode_exp_cfg_t      exp_cfg;
    zvp_exp_restore_phase_t exp_phase;
    zvp_exp_slot_t          exp_target;
    uint64_t                exp_next_try_ms;
    uint64_t                exp_wait_deadline_ms;
    uint64_t                exp_iso_next_ms;
    uint8_t                 exp_iso_retries;
    uint8_t                 exp_iso_done;
    uint8_t                 exp_ap_trim_rounds;
    uint8_t                 exp_ss_trim_rounds;
    uint8_t                 exp_ap_done;
    uint8_t                 exp_ss_done;
    int8_t                  exp_ap_last_delta;
    int8_t                  exp_ss_last_delta;
    int32_t                 exp_prev_ap;
    int32_t                 exp_prev_ss_num;
    int32_t                 exp_prev_ss_den;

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
void zvp_mode_exp_defaults(zvp_mode_exp_cfg_t *cfg);
void zvp_mode_exp_finalize(zvp_mode_exp_cfg_t *cfg);
bool zvp_mode_exp_validate(const zvp_mode_exp_cfg_t *cfg, size_t read_len);
void zvp_mode_preset_load_exp_cfg(zvp_mode_preset_ctx_t *ctx, const zvp_mode_exp_cfg_t *cfg);
void zvp_mode_preset_set_auto_exp(zvp_mode_preset_ctx_t *ctx, bool enable);
bool zvp_exp_reading_is_valid(const zvp_exp_telemetry_t *exp);
void zvp_mode_preset_set_auto_pp(zvp_mode_preset_ctx_t *ctx, bool enable);
void zvp_mode_preset_set_pill_enabled(zvp_mode_preset_ctx_t *ctx, bool enable);
void zvp_mode_preset_cycle_hq_preset(zvp_mode_preset_ctx_t *ctx);

/* Decodes known Sony ZV-E10 fps_sec bytes safely (returns 0 if unverified). */
uint8_t zvp_mode_preset_decode_fps(bool is_4k, bool is_ntsc, uint8_t fps_sec);

/* Clears any pending PP write across sleep/wake so resume never races camera UI. */
void zvp_mode_preset_on_resume(zvp_mode_preset_ctx_t *ctx);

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
