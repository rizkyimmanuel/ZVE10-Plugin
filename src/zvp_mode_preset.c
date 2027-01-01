#include "zvp_mode_preset.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static void mp_logf(const zvp_mode_preset_ctx_t *ctx, const char *fmt, ...)
{
    if (!ctx || !ctx->ops.log_msg || !fmt) {
        return;
    }
    char buf[224];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    ctx->ops.log_msg(buf);
}

static int8_t clamp_pp(int pp)
{
    if (pp < ZVP_MODE_PRESET_PP_MIN) return ZVP_MODE_PRESET_PP_MIN;
    if (pp > ZVP_MODE_PRESET_PP_MAX) return ZVP_MODE_PRESET_PP_MAX;
    return (int8_t)pp;
}

uint32_t zvp_mode_preset_crc32(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t c = ~0u;
    for (size_t i = 0u; i < len; ++i) {
        c ^= p[i];
        for (uint32_t j = 0u; j < 8u; ++j) {
            c = (c >> 1) ^ ((0u - (c & 1u)) & 0xedb88320u);
        }
    }
    return ~c;
}

void zvp_mode_preset_defaults(zvp_mode_preset_cfg_t *cfg)
{
    if (!cfg) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->magic = ZVP_MODE_PRESET_MAGIC;
    cfg->version = (uint16_t)ZVP_MODE_PRESET_VERSION;
    cfg->auto_pp_enabled = 1u;
    cfg->pill_enabled = 1u;
    cfg->last_movie_pp = ZVP_MODE_PRESET_DEFAULT_MOVIE_PP;
    cfg->last_still_pp = ZVP_MODE_PRESET_DEFAULT_STILL_PP;
    cfg->hq_preset = (uint8_t)ZVP_MODE_PRESET_HQ_4K_150M;
    cfg->slow_active = 0u;
    zvp_mode_preset_finalize(cfg);
}

void zvp_mode_preset_finalize(zvp_mode_preset_cfg_t *cfg)
{
    if (!cfg) {
        return;
    }
    cfg->magic = ZVP_MODE_PRESET_MAGIC;
    cfg->version = (uint16_t)ZVP_MODE_PRESET_VERSION;
    cfg->auto_pp_enabled = cfg->auto_pp_enabled ? 1u : 0u;
    cfg->pill_enabled = cfg->pill_enabled ? 1u : 0u;
    cfg->last_movie_pp = clamp_pp(cfg->last_movie_pp);
    cfg->last_still_pp = clamp_pp(cfg->last_still_pp);
    if (cfg->hq_preset >= (uint8_t)ZVP_MODE_PRESET_HQ_COUNT) {
        cfg->hq_preset = (uint8_t)ZVP_MODE_PRESET_HQ_4K_150M;
    }
    cfg->slow_active = cfg->slow_active ? 1u : 0u;
    cfg->crc32 = zvp_mode_preset_crc32(cfg, offsetof(zvp_mode_preset_cfg_t, crc32));
}

bool zvp_mode_preset_validate(const zvp_mode_preset_cfg_t *cfg, size_t read_len)
{
    if (!cfg || read_len != sizeof(*cfg)) {
        return false;
    }
    if (cfg->magic != ZVP_MODE_PRESET_MAGIC ||
        cfg->version != (uint16_t)ZVP_MODE_PRESET_VERSION) {
        return false;
    }
    uint32_t expect = zvp_mode_preset_crc32(cfg, offsetof(zvp_mode_preset_cfg_t, crc32));
    return cfg->crc32 == expect;
}

static void refresh_pill_cache(zvp_mode_preset_ctx_t *ctx, uint64_t now_ms, bool *out_changed)
{
    char next_txt[40];
    zvp_mode_pill_tone_t next_tone = ZVP_MODE_PILL_TONE_PHOTO;
    zvp_mode_preset_format_pill(ctx, now_ms, next_txt, sizeof(next_txt), &next_tone);
    if (strcmp(ctx->pill_text, next_txt) != 0 || ctx->pill_tone != next_tone) {
        snprintf(ctx->pill_text, sizeof(ctx->pill_text), "%s", next_txt);
        ctx->pill_tone = next_tone;
        ctx->pill_dirty = true;
        if (out_changed) {
            *out_changed = true;
        }
    }
}

static const int32_t k_sony_ap_stops[32] = {
    100, 110, 120, 140, 160, 180, 200, 220,
    250, 280, 320, 350, 400, 450, 500, 560,
    630, 710, 800, 900, 1000, 1100, 1300, 1400,
    1600, 1800, 2000, 2200, 2500, 2900, 3200, 3600
};

static const int32_t k_sony_ss_num[52] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 4, 1, 6, 8, 1, 13, 16, 2,
    25, 32, 4, 5, 6, 8, 10, 13, 15, 20,
    25, 30
};

static const int32_t k_sony_ss_den[52] = {
    4000, 3200, 2500, 2000, 1600, 1250, 1000, 800, 640, 500,
    400, 320, 250, 200, 160, 125, 100, 80, 60, 50,
    40, 30, 25, 20, 15, 13, 10, 8, 6, 5,
    4, 3, 10, 2, 10, 10, 1, 10, 10, 1,
    10, 10, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1
};

static int find_ap_stop_idx(int32_t ap_x100)
{
    int best = 0;
    int32_t best_diff = 0x7fffffff;
    for (int i = 0; i < 32; ++i) {
        int32_t d = ap_x100 - k_sony_ap_stops[i];
        if (d < 0) d = -d;
        if (d < best_diff) {
            best_diff = d;
            best = i;
        }
    }
    return best;
}

static int find_ss_stop_idx(int32_t num, int32_t den)
{
    if (num <= 0 || den <= 0) return 0;
    double target = (double)num / (double)den;
    int best = 0;
    double best_err = 1e9;
    for (int i = 0; i < 52; ++i) {
        double v = (double)k_sony_ss_num[i] / (double)k_sony_ss_den[i];
        double ratio = (target > v) ? (target / v) : (v / target);
        if (ratio < best_err) {
            best_err = ratio;
            best = i;
        }
    }
    return best;
}

void zvp_mode_exp_defaults(zvp_mode_exp_cfg_t *cfg)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->magic = ZVP_MODE_EXP_MAGIC;
    cfg->version = (uint16_t)ZVP_MODE_EXP_VERSION;
    cfg->enabled = 0u; /* Default OFF until user explicitly enables */
    cfg->ap_step_dir = ZVP_EXP_DEFAULT_AP_DIR;
    cfg->ss_step_dir = ZVP_EXP_DEFAULT_SS_DIR;
    zvp_mode_exp_finalize(cfg);
}

static int8_t sanitize_dir(int8_t d, int8_t def)
{
    if (d > 0) return 1;
    if (d < 0) return -1;
    return def;
}

void zvp_mode_exp_finalize(zvp_mode_exp_cfg_t *cfg)
{
    if (!cfg) return;
    cfg->magic = ZVP_MODE_EXP_MAGIC;
    cfg->version = (uint16_t)ZVP_MODE_EXP_VERSION;
    cfg->enabled = cfg->enabled ? 1u : 0u;
    cfg->ap_step_dir = sanitize_dir(cfg->ap_step_dir, ZVP_EXP_DEFAULT_AP_DIR);
    cfg->ss_step_dir = sanitize_dir(cfg->ss_step_dir, ZVP_EXP_DEFAULT_SS_DIR);
    cfg->still.valid = cfg->still.valid ? 1u : 0u;
    cfg->movie.valid = cfg->movie.valid ? 1u : 0u;
    cfg->crc32 = zvp_mode_preset_crc32(cfg, offsetof(zvp_mode_exp_cfg_t, crc32));
}

bool zvp_mode_exp_validate(const zvp_mode_exp_cfg_t *cfg, size_t read_len)
{
    if (!cfg || read_len != sizeof(*cfg)) {
        return false;
    }
    if (cfg->magic != ZVP_MODE_EXP_MAGIC ||
        cfg->version != (uint16_t)ZVP_MODE_EXP_VERSION) {
        return false;
    }
    uint32_t expect = zvp_mode_preset_crc32(cfg, offsetof(zvp_mode_exp_cfg_t, crc32));
    return cfg->crc32 == expect;
}

static bool exp_cam_is_ready(const zvp_exp_telemetry_t *exp)
{
    if (!exp) return false;
    if (exp->exp_mode <= 0) return false;
    if (exp->ap_mask == 0u && exp->ss_mask == 0u && exp->iso_mask == 0u) return false;
    if (exp->iso_49_ok && exp->iso_49 == 255) return false;
    return true;
}

static bool exp_ap_is_valid(const zvp_exp_telemetry_t *exp)
{
    if (!exp) return false;
    if ((exp->ap_mask & 0x7u) != 0x7u) return false;
    if (exp->ap_vals[0] <= 0 || exp->ap_vals[1] <= 0 || exp->ap_vals[2] <= exp->ap_vals[1]) {
        return false;
    }
    return true;
}

static bool exp_core_is_valid(const zvp_exp_telemetry_t *exp)
{
    if (!exp) return false;
    if (exp->exp_mode != ZVP_EXP_MODE_MANUAL) return false;
    if ((exp->ss_mask & 0x3fu) != 0x3fu) return false;
    for (int i = 0; i < 6; ++i) {
        if (exp->ss_vals[i] <= 0) return false;
    }
    if (exp->ss_vals[2] == exp->ss_vals[4] && exp->ss_vals[3] == exp->ss_vals[5]) {
        return false;
    }
    if ((exp->iso_mask & 0x3fu) != 0x3fu) return false;
    if (exp->iso_vals[4] <= exp->iso_vals[3] || exp->iso_vals[5] == 0) {
        return false;
    }
    if (exp->iso_49_ok && exp->iso_49 == 255) {
        return false;
    }
    return true;
}

bool zvp_exp_reading_is_valid(const zvp_exp_telemetry_t *exp)
{
    return exp_core_is_valid(exp) && exp_ap_is_valid(exp);
}

static void exp_capture_slot(zvp_exp_slot_t *slot, const zvp_exp_telemetry_t *exp)
{
    if (!slot || !exp || !exp_core_is_valid(exp)) return;
    slot->valid = 1u;
    if (exp_ap_is_valid(exp)) {
        slot->ap_x100 = exp->ap_vals[0];
    }
    slot->ss_num = exp->ss_vals[0];
    slot->ss_den = exp->ss_vals[1];
    slot->iso_idx = exp->iso_vals[2];
}

static int cmp_rat(int32_t n1, int32_t d1, int32_t n2, int32_t d2)
{
    if (n1 <= 0 || d1 <= 0 || n2 <= 0 || d2 <= 0) return 0;
    uint64_t lhs = (uint64_t)(uint32_t)n1 * (uint64_t)(uint32_t)d2;
    uint64_t rhs = (uint64_t)(uint32_t)n2 * (uint64_t)(uint32_t)d1;
    if (lhs < rhs) return -1;
    if (lhs > rhs) return 1;
    return 0;
}

static void exp_cancel(zvp_mode_preset_ctx_t *ctx)
{
    ctx->exp_phase = ZVP_EXP_IDLE;
    ctx->exp_iso_retries = 0u;
    ctx->exp_iso_done = 0u;
    ctx->exp_iso_next_ms = 0u;
    ctx->exp_ap_trim_rounds = 0u;
    ctx->exp_ss_trim_rounds = 0u;
    ctx->exp_ap_done = 0u;
    ctx->exp_ss_done = 0u;
    ctx->exp_ap_last_delta = 0;
    ctx->exp_ss_last_delta = 0;
}

void zvp_mode_preset_load_exp_cfg(zvp_mode_preset_ctx_t *ctx, const zvp_mode_exp_cfg_t *cfg)
{
    if (!ctx || !cfg) return;
    ctx->exp_cfg = *cfg;
    zvp_mode_exp_finalize(&ctx->exp_cfg);
    exp_cancel(ctx);
}

void zvp_mode_preset_set_auto_exp(zvp_mode_preset_ctx_t *ctx, bool enable)
{
    if (!ctx) return;
    ctx->exp_cfg.enabled = enable ? 1u : 0u;
    exp_cancel(ctx);
    if (enable && zvp_exp_reading_is_valid(&ctx->exp_last)) {
        if (ctx->observed_mode == ZVP_MODE_PRESET_CAM_MOVIE) {
            exp_capture_slot(&ctx->exp_cfg.movie, &ctx->exp_last);
        } else if (ctx->observed_mode == ZVP_MODE_PRESET_CAM_STILL) {
            exp_capture_slot(&ctx->exp_cfg.still, &ctx->exp_last);
        }
    }
    zvp_mode_exp_finalize(&ctx->exp_cfg);
    mp_logf(ctx, "[mode_exp] auto_exp=%u (st_ok=%u mv_ok=%u)",
            (unsigned)ctx->exp_cfg.enabled,
            (unsigned)ctx->exp_cfg.still.valid,
            (unsigned)ctx->exp_cfg.movie.valid);
}

void zvp_mode_preset_init(zvp_mode_preset_ctx_t *ctx, const zvp_mode_preset_ops_t *ops)
{
    if (!ctx) {
        return;
    }
    memset(ctx, 0, sizeof(*ctx));
    zvp_mode_preset_defaults(&ctx->cfg);
    zvp_mode_exp_defaults(&ctx->exp_cfg);
    if (ops) {
        ctx->ops = *ops;
    }
    ctx->current_pp = -1;
    ctx->pp_target = -1;
    ctx->initialized = true;
    refresh_pill_cache(ctx, 0u, NULL);
}

void zvp_mode_preset_load_cfg(zvp_mode_preset_ctx_t *ctx, const zvp_mode_preset_cfg_t *cfg)
{
    if (!ctx || !cfg) {
        return;
    }
    ctx->cfg = *cfg;
    zvp_mode_preset_finalize(&ctx->cfg);
    refresh_pill_cache(ctx, ctx->last_poll_ms, NULL);
}

static void set_notice(zvp_mode_preset_ctx_t *ctx, uint64_t now_ms, const char *txt, uint64_t dur_ms)
{
    snprintf(ctx->notice_text, sizeof(ctx->notice_text), "%s", txt ? txt : "");
    ctx->notice_until_ms = now_ms + dur_ms;
    refresh_pill_cache(ctx, now_ms, NULL);
}

void zvp_mode_preset_set_auto_pp(zvp_mode_preset_ctx_t *ctx, bool enable)
{
    if (!ctx) return;
    ctx->cfg.auto_pp_enabled = enable ? 1u : 0u;
    if (!enable) {
        ctx->pp_switch_pending = false;
        ctx->pp_retries = 0u;
    }
    zvp_mode_preset_finalize(&ctx->cfg);
    refresh_pill_cache(ctx, ctx->last_poll_ms, NULL);
}

void zvp_mode_preset_set_pill_enabled(zvp_mode_preset_ctx_t *ctx, bool enable)
{
    if (!ctx) return;
    ctx->cfg.pill_enabled = enable ? 1u : 0u;
    zvp_mode_preset_finalize(&ctx->cfg);
    ctx->pill_dirty = true;
}

void zvp_mode_preset_cycle_hq_preset(zvp_mode_preset_ctx_t *ctx)
{
    if (!ctx) return;
    ctx->cfg.hq_preset = (uint8_t)((ctx->cfg.hq_preset + 1u) % (uint8_t)ZVP_MODE_PRESET_HQ_COUNT);
    zvp_mode_preset_finalize(&ctx->cfg);
    refresh_pill_cache(ctx, ctx->last_poll_ms, NULL);
}

uint8_t zvp_mode_preset_decode_fps(bool is_4k, bool is_ntsc, uint8_t fps_sec)
{
    if (is_4k) {
        if (fps_sec == 3u) return 24u;
        if (fps_sec == 2u) return is_ntsc ? 30u : 25u;
        return 0u;
    }
    /* HD: verified from movie_sync (3=24p, 2=30p/25p on NTSC/PAL).
     * 50p/60p/100p/120p raw codes vary by region/table; return 0 until confirmed on camera. */
    if (fps_sec == 3u) return 24u;
    if (fps_sec == 2u) return is_ntsc ? 30u : 25u;
    return 0u;
}

static void pp_label_str(int pp, char *buf, size_t cap)
{
    if (pp < 0) {
        snprintf(buf, cap, "PP--");
    } else if (pp == 0) {
        snprintf(buf, cap, "OFF");
    } else {
        snprintf(buf, cap, "PP%d", pp);
    }
}

void zvp_mode_preset_format_pill(const zvp_mode_preset_ctx_t *ctx, uint64_t now_ms,
                                char *out_text, size_t cap,
                                zvp_mode_pill_tone_t *out_tone)
{
    if (!out_text || cap == 0u) {
        return;
    }
    if (!ctx) {
        out_text[0] = '\0';
        if (out_tone) *out_tone = ZVP_MODE_PILL_TONE_PHOTO;
        return;
    }

    if (ctx->notice_text[0] && ctx->notice_until_ms != 0u && now_ms < ctx->notice_until_ms) {
        snprintf(out_text, cap, "%s", ctx->notice_text);
        if (out_tone) {
            *out_tone = ctx->is_recording ? ZVP_MODE_PILL_TONE_REC : ZVP_MODE_PILL_TONE_WARN;
        }
        return;
    }

    char pp_str[12];
    pp_label_str(ctx->current_pp, pp_str, sizeof(pp_str));

    if (ctx->stable_mode == ZVP_MODE_PRESET_CAM_MOVIE || ctx->observed_mode == ZVP_MODE_PRESET_CAM_MOVIE) {
        const char *tag = "";
        const char *res = "MV";
        char fps_buf[8] = "";
        bool is_hq = false;
        bool is_slow = false;

        if (ctx->movie_info.valid) {
            is_hq = ctx->movie_info.hires_active;
            tag = is_hq ? "HQ " : "";
            res = ctx->movie_info.is_4k ? "4K" : "HD";
            if (ctx->movie_info.fps_num > 0u) {
                snprintf(fps_buf, sizeof(fps_buf), " %up", (unsigned)ctx->movie_info.fps_num);
                is_slow = (ctx->movie_info.fps_num >= 50u);
            } else if (!is_hq) {
                /* Unknown HD fps_sec (e.g. 50p/60p/100p/120p before raw mapping): show raw hint cleanly */
                is_slow = (ctx->cfg.slow_active != 0u);
            }
        } else {
            bool ntsc = ctx->tv_known ? ctx->is_ntsc : false;
            res = ctx->cfg.slow_active ? "SLOW" : "HQ";
            snprintf(fps_buf, sizeof(fps_buf), " %s",
                     ctx->cfg.slow_active ? (ntsc ? "60p" : "50p")
                                          : (ntsc ? "30p" : "25p"));
            is_slow = (ctx->cfg.slow_active != 0u);
            is_hq = !is_slow;
        }

        if (ctx->is_recording) {
            snprintf(out_text, cap, "REC %s%s%s | %s", tag, res, fps_buf, pp_str);
            if (out_tone) *out_tone = ZVP_MODE_PILL_TONE_REC;
        } else {
            snprintf(out_text, cap, "%s%s%s | %s", tag, res, fps_buf, pp_str);
            if (out_tone) {
                *out_tone = is_hq ? ZVP_MODE_PILL_TONE_HQ
                                  : (is_slow ? ZVP_MODE_PILL_TONE_SLOW
                                             : ZVP_MODE_PILL_TONE_PHOTO);
            }
        }
        return;
    }

    snprintf(out_text, cap, "PHOTO | %s", pp_str);
    if (out_tone) {
        *out_tone = (ctx->current_pp > 0 && ctx->cfg.auto_pp_enabled)
                        ? ZVP_MODE_PILL_TONE_WARN
                        : ZVP_MODE_PILL_TONE_PHOTO;
    }
}

void zvp_mode_preset_on_resume(zvp_mode_preset_ctx_t *ctx)
{
    if (!ctx) return;
    ctx->pp_switch_pending = false;
    ctx->pp_retries = 0u;
    exp_cancel(ctx);
    ctx->in_playback = false;
    ctx->in_camera_menu = false;
    ctx->last_poll_ms = 0u;
    ctx->last_movie_poll_ms = 0u;
    ctx->last_exp_poll_ms = 0u;
    ctx->exp_logged = false;
    memset(&ctx->exp_last, 0, sizeof(ctx->exp_last));
    ctx->pill_dirty = true;
}

static bool exp_fire_ap_burst(zvp_mode_preset_ctx_t *ctx, int32_t cur_ap, int32_t target_ap)
{
    if (!ctx->ops.step_ap || cur_ap == target_ap) {
        return false;
    }
    int cur_i = find_ap_stop_idx(cur_ap);
    int tgt_i = find_ap_stop_idx(target_ap);
    int diff = tgt_i - cur_i;
    if (diff == 0) {
        diff = (target_ap > cur_ap) ? 1 : -1;
    }
    int8_t dir = sanitize_dir(ctx->exp_cfg.ap_step_dir, ZVP_EXP_DEFAULT_AP_DIR);
    int8_t delta = (diff > 0) ? dir : (int8_t)(-dir);
    int steps = (diff > 0) ? diff : -diff;
    if (steps > ZVP_EXP_MAX_BURST_STEPS) {
        steps = ZVP_EXP_MAX_BURST_STEPS;
    }
    ctx->exp_prev_ap = cur_ap;
    ctx->exp_ap_last_delta = delta;
    for (int i = 0; i < steps; ++i) {
        (void)ctx->ops.step_ap((int)delta);
    }
    mp_logf(ctx, "[mode_exp] AP burst %d -> %d (steps=%d delta=%d)",
            (int)cur_ap, (int)target_ap, steps, (int)delta);
    return true;
}

static bool exp_fire_ss_burst(zvp_mode_preset_ctx_t *ctx,
                              int32_t cn, int32_t cd, int32_t tn, int32_t td)
{
    if (!ctx->ops.step_ss || cmp_rat(cn, cd, tn, td) == 0) {
        return false;
    }
    int cur_i = find_ss_stop_idx(cn, cd);
    int tgt_i = find_ss_stop_idx(tn, td);
    int diff = tgt_i - cur_i;
    if (diff == 0) {
        diff = (cmp_rat(cn, cd, tn, td) < 0) ? 1 : -1;
    }
    int8_t dir = sanitize_dir(ctx->exp_cfg.ss_step_dir, ZVP_EXP_DEFAULT_SS_DIR);
    int8_t delta = (diff > 0) ? dir : (int8_t)(-dir);
    int steps = (diff > 0) ? diff : -diff;
    if (steps > ZVP_EXP_MAX_BURST_STEPS) {
        steps = ZVP_EXP_MAX_BURST_STEPS;
    }
    ctx->exp_prev_ss_num = cn;
    ctx->exp_prev_ss_den = cd;
    ctx->exp_ss_last_delta = delta;
    for (int i = 0; i < steps; ++i) {
        (void)ctx->ops.step_ss((int)delta);
    }
    mp_logf(ctx, "[mode_exp] SS burst %d/%d -> %d/%d (steps=%d delta=%d)",
            (int)cn, (int)cd, (int)tn, (int)td, steps, (int)delta);
    return true;
}

static void exp_try_iso(zvp_mode_preset_ctx_t *ctx, const zvp_exp_telemetry_t *exp, uint64_t now_ms)
{
    if (ctx->exp_iso_done) {
        return;
    }
    if (ctx->pp_switch_pending && now_ms < ctx->exp_wait_deadline_ms) {
        return;
    }
    if (now_ms < ctx->exp_iso_next_ms) {
        return;
    }
    int target_iso = ctx->exp_target.iso_idx;
    if (target_iso == 0 || !ctx->ops.apply_iso) {
        /* Keep AUTO ISO untouched until index 0 is verified on hardware. */
        ctx->exp_iso_done = 1u;
        return;
    }
    int min_iso = exp->iso_vals[3];
    int max_iso = exp->iso_vals[4];
    if (target_iso < min_iso) target_iso = min_iso;
    if (target_iso > max_iso) target_iso = max_iso;
    int cur_iso = exp->iso_vals[2];
    if (cur_iso == target_iso) {
        mp_logf(ctx, "[mode_exp] ISO ok=%d", cur_iso);
        ctx->exp_iso_done = 1u;
        return;
    }
    if (ctx->exp_iso_retries >= ZVP_EXP_MAX_ISO_RETRIES) {
        mp_logf(ctx, "[mode_exp] ISO gave up want=%d got=%d", target_iso, cur_iso);
        ctx->exp_iso_done = 1u;
        return;
    }
    ctx->exp_iso_retries++;
    bool ok = ctx->ops.apply_iso(target_iso);
    mp_logf(ctx, "[mode_exp] ISO set %d -> %d try=%u ok=%d",
            cur_iso, target_iso, (unsigned)ctx->exp_iso_retries, ok ? 1 : 0);
    ctx->exp_iso_next_ms = now_ms + ZVP_EXP_ISO_SETTLE_MS;
}

static void exp_step_restore(zvp_mode_preset_ctx_t *ctx, const zvp_exp_telemetry_t *exp,
                             bool core_valid, uint64_t now_ms)
{
    if (!ctx->exp_cfg.enabled) {
        exp_cancel(ctx);
        return;
    }
    if (!core_valid) {
        if (ctx->exp_phase != ZVP_EXP_DEBOUNCE) {
            exp_cancel(ctx);
        }
        return;
    }

    bool ap_ok = exp_ap_is_valid(exp) && ctx->exp_target.ap_x100 > 0;
    int32_t target_ap = ctx->exp_target.ap_x100;
    int32_t cur_ap = exp->ap_vals[0];
    if (ap_ok) {
        if (target_ap < exp->ap_vals[1]) target_ap = exp->ap_vals[1];
        if (target_ap > exp->ap_vals[2]) target_ap = exp->ap_vals[2];
    }

    int32_t tn = ctx->exp_target.ss_num;
    int32_t td = ctx->exp_target.ss_den;
    if (cmp_rat(tn, td, exp->ss_vals[2], exp->ss_vals[3]) < 0) {
        tn = exp->ss_vals[2]; td = exp->ss_vals[3];
    }
    if (cmp_rat(tn, td, exp->ss_vals[4], exp->ss_vals[5]) > 0) {
        tn = exp->ss_vals[4]; td = exp->ss_vals[5];
    }
    int32_t cn = exp->ss_vals[0];
    int32_t cd = exp->ss_vals[1];

    /* Always advance ISO in parallel as soon as Auto-PP has finished. */
    if (ctx->exp_phase != ZVP_EXP_DEBOUNCE || now_ms >= ctx->exp_next_try_ms) {
        exp_try_iso(ctx, exp, now_ms);
    }

    if (ctx->exp_phase == ZVP_EXP_DEBOUNCE) {
        if (now_ms < ctx->exp_next_try_ms) {
            return;
        }
        /* Wait for Auto-PP to settle before stepping AP/SS so ObjCamera never drops IPC calls. */
        if (ctx->pp_switch_pending && now_ms < ctx->exp_wait_deadline_ms) {
            return;
        }
        bool ap_sent = ap_ok ? exp_fire_ap_burst(ctx, cur_ap, target_ap) : false;
        bool ss_sent = exp_fire_ss_burst(ctx, cn, cd, tn, td);
        if (!ap_sent) ctx->exp_ap_done = 1u;
        if (!ss_sent) ctx->exp_ss_done = 1u;
        if (ap_sent || ss_sent) {
            ctx->exp_phase = ZVP_EXP_SETTLE_BURST;
            ctx->exp_next_try_ms = now_ms + ZVP_EXP_BURST_SETTLE_MS;
            return;
        }
        if (ctx->exp_iso_done) {
            exp_cancel(ctx);
        } else {
            ctx->exp_phase = ZVP_EXP_WAIT_ISO;
        }
        return;
    }

    if (ctx->exp_phase == ZVP_EXP_SETTLE_BURST) {
        if (now_ms < ctx->exp_next_try_ms) {
            return;
        }
        bool re_sent = false;
        if (!ctx->exp_ap_done) {
            if (!ap_ok) {
                ctx->exp_ap_done = 1u;
            } else if (cur_ap == target_ap) {
                mp_logf(ctx, "[mode_exp] AP ok=%d", (int)cur_ap);
                ctx->exp_ap_done = 1u;
            } else if (cur_ap == ctx->exp_prev_ap) {
                mp_logf(ctx, "[mode_exp] AP stalled at %d want=%d", (int)cur_ap, (int)target_ap);
                ctx->exp_ap_done = 1u;
            } else {
                /* Self-correct polarity if burst moved away from target. */
                if (ctx->exp_ap_last_delta != 0) {
                    int8_t actual_dir = (cur_ap > ctx->exp_prev_ap)
                                            ? ctx->exp_ap_last_delta
                                            : (int8_t)(-ctx->exp_ap_last_delta);
                    if (actual_dir != ctx->exp_cfg.ap_step_dir) {
                        ctx->exp_cfg.ap_step_dir = actual_dir;
                        zvp_mode_exp_finalize(&ctx->exp_cfg);
                        if (ctx->ops.save_exp_cfg) ctx->ops.save_exp_cfg();
                        mp_logf(ctx, "[mode_exp] AP dir fixed=%d", (int)actual_dir);
                    }
                }
                if (ctx->exp_ap_trim_rounds >= ZVP_EXP_MAX_TRIM_ROUNDS) {
                    mp_logf(ctx, "[mode_exp] AP trim stop cur=%d want=%d", (int)cur_ap, (int)target_ap);
                    ctx->exp_ap_done = 1u;
                } else {
                    ctx->exp_ap_trim_rounds++;
                    re_sent = exp_fire_ap_burst(ctx, cur_ap, target_ap) || re_sent;
                }
            }
        }
        if (!ctx->exp_ss_done) {
            int cur_cmp = cmp_rat(cn, cd, tn, td);
            int move_cmp = cmp_rat(cn, cd, ctx->exp_prev_ss_num, ctx->exp_prev_ss_den);
            if (cur_cmp == 0) {
                mp_logf(ctx, "[mode_exp] SS ok=%d/%d", (int)cn, (int)cd);
                ctx->exp_ss_done = 1u;
            } else if (move_cmp == 0) {
                mp_logf(ctx, "[mode_exp] SS stalled at %d/%d want=%d/%d",
                        (int)cn, (int)cd, (int)tn, (int)td);
                ctx->exp_ss_done = 1u;
            } else {
                if (ctx->exp_ss_last_delta != 0) {
                    int8_t actual_dir = (move_cmp > 0)
                                            ? ctx->exp_ss_last_delta
                                            : (int8_t)(-ctx->exp_ss_last_delta);
                    if (actual_dir != ctx->exp_cfg.ss_step_dir) {
                        ctx->exp_cfg.ss_step_dir = actual_dir;
                        zvp_mode_exp_finalize(&ctx->exp_cfg);
                        if (ctx->ops.save_exp_cfg) ctx->ops.save_exp_cfg();
                        mp_logf(ctx, "[mode_exp] SS dir fixed=%d", (int)actual_dir);
                    }
                }
                if (ctx->exp_ss_trim_rounds >= ZVP_EXP_MAX_TRIM_ROUNDS) {
                    mp_logf(ctx, "[mode_exp] SS trim stop cur=%d/%d want=%d/%d",
                            (int)cn, (int)cd, (int)tn, (int)td);
                    ctx->exp_ss_done = 1u;
                } else {
                    ctx->exp_ss_trim_rounds++;
                    re_sent = exp_fire_ss_burst(ctx, cn, cd, tn, td) || re_sent;
                }
            }
        }
        if (re_sent) {
            ctx->exp_next_try_ms = now_ms + ZVP_EXP_BURST_SETTLE_MS;
            return;
        }
        if (ctx->exp_iso_done) {
            exp_cancel(ctx);
        } else {
            ctx->exp_phase = ZVP_EXP_WAIT_ISO;
        }
        return;
    }

    if (ctx->exp_phase == ZVP_EXP_WAIT_ISO && ctx->exp_iso_done) {
        exp_cancel(ctx);
    }
}

bool zvp_mode_preset_tick(zvp_mode_preset_ctx_t *ctx, uint64_t now_ms)
{
    if (!ctx || !ctx->initialized) {
        return false;
    }

    bool changed = ctx->pill_dirty;
    ctx->pill_dirty = false;
    if (ctx->notice_until_ms != 0u && now_ms >= ctx->notice_until_ms) {
        ctx->notice_until_ms = 0u;
        ctx->notice_text[0] = '\0';
        changed = true;
    }

    uint64_t poll_interval = (ctx->exp_phase != ZVP_EXP_IDLE || ctx->pp_switch_pending)
                                 ? 100u
                                 : ZVP_MODE_PRESET_POLL_MS;
    if (ctx->last_poll_ms != 0u && now_ms >= ctx->last_poll_ms &&
        (now_ms - ctx->last_poll_ms) < poll_interval) {
        if (changed) {
            refresh_pill_cache(ctx, now_ms, &changed);
        }
        return changed;
    }
    ctx->last_poll_ms = now_ms;

    if (!ctx->tv_known && ctx->ops.read_tv_is_ntsc) {
        bool ntsc = false;
        if (ctx->ops.read_tv_is_ntsc(&ntsc)) {
            ctx->is_ntsc = ntsc;
            ctx->tv_known = true;
            mp_logf(ctx, "[mode_preset] tv_sys=%s", ntsc ? "NTSC" : "PAL");
        }
    }

    bool movie_mode = false, recording = false, menu_open = false, playback = false;
    bool flags_ok = (ctx->ops.read_shoot_flags != NULL) &&
                    ctx->ops.read_shoot_flags(&movie_mode, &recording, &menu_open, &playback);

    /* Probe ObjCamera readiness once when due, on potential mode change, or before apply_pp.
     * During sleep teardown or deep-sleep STR wake, ObjCamera reports exp_mode=0 / empty masks /
     * iso_49=255 and movie_mode transiently reads 0: NEVER fire apply_pp or corrupt mode state
     * while ObjCamera is asleep or half-awake (prevents System Error on wake). */
    bool can_touch_pp = flags_ok && !recording && !menu_open && !playback;
    zvp_mode_preset_cam_t cur_cand = movie_mode ? ZVP_MODE_PRESET_CAM_MOVIE
                                                : ZVP_MODE_PRESET_CAM_STILL;
    bool mode_would_change = flags_ok && (cur_cand != ctx->observed_mode);
    bool pp_try_due = ctx->pp_switch_pending && can_touch_pp && ctx->cfg.auto_pp_enabled &&
                      now_ms >= ctx->pp_next_try_ms;
    bool exp_poll_due = (ctx->exp_phase != ZVP_EXP_IDLE) ||
                        mode_would_change || pp_try_due ||
                        (ctx->last_exp_poll_ms == 0u ||
                         now_ms < ctx->last_exp_poll_ms ||
                         (now_ms - ctx->last_exp_poll_ms) >= ZVP_EXP_PROBE_POLL_MS);
    zvp_exp_telemetry_t exp_cur;
    memset(&exp_cur, 0, sizeof(exp_cur));
    bool exp_read_ok = false;
    bool cam_ready = true;
    if (can_touch_pp && exp_poll_due && ctx->ops.read_exp) {
        ctx->last_exp_poll_ms = now_ms;
        exp_read_ok = ctx->ops.read_exp(&exp_cur);
        cam_ready = exp_read_ok && exp_cam_is_ready(&exp_cur);
    } else if (ctx->ops.read_exp && ctx->exp_logged) {
        cam_ready = exp_cam_is_ready(&ctx->exp_last);
    }

    if (flags_ok) {
        if (ctx->is_recording != recording ||
            ctx->in_camera_menu != menu_open ||
            ctx->in_playback != playback) {
            changed = true;
        }
        ctx->is_recording = recording;
        ctx->in_camera_menu = menu_open;
        ctx->in_playback = playback;

        zvp_mode_preset_cam_t cur = cur_cand;
        if (cur != ctx->observed_mode && (!can_touch_pp || cam_ready)) {
            zvp_mode_preset_cam_t prev = ctx->observed_mode;
            ctx->observed_mode = cur;
            ctx->mode_change_ms = now_ms;
            /* Save user's last PP of the mode we are leaving ONLY if it had fully settled. */
            if (!ctx->pp_switch_pending && ctx->stable_mode == prev && ctx->current_pp >= 0) {
                if (prev == ZVP_MODE_PRESET_CAM_MOVIE) {
                    ctx->cfg.last_movie_pp = clamp_pp(ctx->current_pp);
                    zvp_mode_preset_finalize(&ctx->cfg);
                } else if (prev == ZVP_MODE_PRESET_CAM_STILL) {
                    ctx->cfg.last_still_pp = clamp_pp(ctx->current_pp);
                    zvp_mode_preset_finalize(&ctx->cfg);
                }
            }
            /* Save user's last valid M exposure of the mode we are leaving ONLY if settled (never mid-restore or mid-PP). */
            if (ctx->exp_phase == ZVP_EXP_IDLE && !ctx->pp_switch_pending &&
                ctx->stable_mode == prev && exp_core_is_valid(&ctx->exp_last)) {
                bool saved_slot = false;
                if (prev == ZVP_MODE_PRESET_CAM_MOVIE) {
                    exp_capture_slot(&ctx->exp_cfg.movie, &ctx->exp_last);
                    saved_slot = true;
                } else if (prev == ZVP_MODE_PRESET_CAM_STILL) {
                    exp_capture_slot(&ctx->exp_cfg.still, &ctx->exp_last);
                    saved_slot = true;
                }
                if (saved_slot) {
                    zvp_mode_exp_finalize(&ctx->exp_cfg);
                    if (ctx->ops.save_exp_cfg) ctx->ops.save_exp_cfg();
                }
            }
            exp_cancel(ctx);
            if (prev != ZVP_MODE_PRESET_CAM_UNKNOWN) {
                ctx->pp_switch_pending = (ctx->cfg.auto_pp_enabled != 0u);
                ctx->pp_target = (cur == ZVP_MODE_PRESET_CAM_MOVIE)
                                     ? (int)ctx->cfg.last_movie_pp
                                     : (int)ctx->cfg.last_still_pp;
                ctx->pp_retries = 0u;
                ctx->pp_next_try_ms = now_ms + ZVP_MODE_PRESET_DEBOUNCE_MS;
                if (ctx->exp_cfg.enabled) {
                    const zvp_exp_slot_t *dst = (cur == ZVP_MODE_PRESET_CAM_MOVIE)
                                                    ? &ctx->exp_cfg.movie
                                                    : &ctx->exp_cfg.still;
                    if (dst->valid) {
                        ctx->exp_phase = ZVP_EXP_DEBOUNCE;
                        ctx->exp_target = *dst;
                        ctx->exp_next_try_ms = now_ms + ZVP_MODE_PRESET_DEBOUNCE_MS;
                        ctx->exp_wait_deadline_ms = now_ms + ZVP_EXP_WAIT_PP_MAX_MS;
                        mp_logf(ctx, "[mode_exp] queued mode=%d want ap=%d ss=%d/%d iso=%d",
                                (int)cur, (int)dst->ap_x100, (int)dst->ss_num,
                                (int)dst->ss_den, (int)dst->iso_idx);
                    }
                }
            }
            changed = true;
        }
    }

    if (!can_touch_pp && ctx->exp_phase != ZVP_EXP_IDLE) {
        exp_cancel(ctx);
    }

    /* Read REAL movie resolution / fps / hires state when in Movie standby (throttled, zero writes). */
    bool movie_poll_due = (ctx->last_movie_poll_ms == 0u ||
                           now_ms < ctx->last_movie_poll_ms ||
                           (now_ms - ctx->last_movie_poll_ms) >= ZVP_MODE_PRESET_MOVIE_POLL_MS ||
                           !ctx->movie_info.valid);
    if (can_touch_pp && movie_poll_due && ctx->ops.read_movie_info &&
        ctx->observed_mode == ZVP_MODE_PRESET_CAM_MOVIE) {
        ctx->last_movie_poll_ms = now_ms;
        zvp_mode_preset_movie_info_t mi;
        memset(&mi, 0, sizeof(mi));
        if (ctx->ops.read_movie_info(&mi) && mi.valid) {
            if (mi.fps_num == 0u) {
                mi.fps_num = zvp_mode_preset_decode_fps(mi.is_4k,
                                                        ctx->tv_known ? ctx->is_ntsc : false,
                                                        mi.raw_fps_sec);
            }
            uint32_t sig = ((uint32_t)mi.is_4k << 28) |
                           ((uint32_t)mi.hires_mode << 20) |
                           ((uint32_t)mi.raw_sz << 16) |
                           ((uint32_t)mi.raw_fps_sec << 8) |
                           (uint32_t)mi.raw_rec_spec;
            if (!ctx->movie_sig_logged || ctx->last_movie_sig != sig) {
                ctx->movie_sig_logged = true;
                ctx->last_movie_sig = sig;
                ctx->movie_info = mi;
                changed = true;
                mp_logf(ctx,
                        "[mode_preset] movie_bk %s hires=%u sz=%u fmt=%u sp52=%u pri=%u sec=%u spec=%u fps=%u",
                        mi.is_4k ? "4K" : "HD", (unsigned)mi.hires_mode,
                        (unsigned)mi.raw_sz, (unsigned)mi.raw_fmt, (unsigned)mi.raw_sp52,
                        (unsigned)mi.raw_fps_pri, (unsigned)mi.raw_fps_sec,
                        (unsigned)mi.raw_rec_spec, (unsigned)mi.fps_num);
            } else {
                ctx->movie_info = mi;
            }
        }
    }

    /* Refresh actual PP only when standby so we never contend with recording/menus. */
    if (can_touch_pp && ctx->ops.read_pp) {
        int pp = -1;
        if (ctx->ops.read_pp(&pp) && pp >= ZVP_MODE_PRESET_PP_MIN && pp <= ZVP_MODE_PRESET_PP_MAX) {
            ctx->pp_available = true;
            if (ctx->current_pp != pp) {
                ctx->current_pp = pp;
                changed = true;
            }
            /* Track live user PP adjustments only when no auto-switch is pending
             * and mode has settled past debounce. */
            if (!ctx->pp_switch_pending && ctx->observed_mode != ZVP_MODE_PRESET_CAM_UNKNOWN &&
                ctx->stable_mode == ctx->observed_mode) {
                if (ctx->stable_mode == ZVP_MODE_PRESET_CAM_MOVIE &&
                    ctx->cfg.last_movie_pp != (int8_t)pp) {
                    ctx->cfg.last_movie_pp = (int8_t)pp;
                    zvp_mode_preset_finalize(&ctx->cfg);
                } else if (ctx->stable_mode == ZVP_MODE_PRESET_CAM_STILL &&
                           ctx->cfg.last_still_pp != (int8_t)pp) {
                    ctx->cfg.last_still_pp = (int8_t)pp;
                    zvp_mode_preset_finalize(&ctx->cfg);
                }
            }
        } else if (ctx->pp_available) {
            /* Keep last known state without spamming logs */
        }
    }

    /* Read-only exposure + Lens ID probe & guarded Auto Exp restore state machine. */
    if (exp_read_ok) {
        zvp_exp_telemetry_t exp = exp_cur;
        {
            bool core_valid = exp_core_is_valid(&exp);
            if (!ctx->exp_logged || memcmp(&ctx->exp_last, &exp, sizeof(exp)) != 0) {
                ctx->exp_last = exp;
                ctx->exp_logged = true;
                mp_logf(ctx,
                        "[exp_probe] mv=%d em=%d ap=%d,%d,%d,%d,%d am=0x%x ss=%d/%d,%d/%d,%d/%d sm=0x%x",
                        (ctx->observed_mode == ZVP_MODE_PRESET_CAM_MOVIE) ? 1 : 0,
                        (int)exp.exp_mode,
                        (int)exp.ap_vals[0], (int)exp.ap_vals[1], (int)exp.ap_vals[2],
                        (int)exp.ap_vals[3], (int)exp.ap_vals[4], (unsigned)exp.ap_mask,
                        (int)exp.ss_vals[0], (int)exp.ss_vals[1],
                        (int)exp.ss_vals[2], (int)exp.ss_vals[3],
                        (int)exp.ss_vals[4], (int)exp.ss_vals[5], (unsigned)exp.ss_mask);
                mp_logf(ctx,
                        "[exp_iso] i48=%d,%d,%d,%d,%d,%d im=0x%x i49=%d(%u) i4a=%d(%u) bk=%d,%d(0x%x)",
                        (int)exp.iso_vals[0], (int)exp.iso_vals[1], (int)exp.iso_vals[2],
                        (int)exp.iso_vals[3], (int)exp.iso_vals[4], (int)exp.iso_vals[5],
                        (unsigned)exp.iso_mask,
                        (int)exp.iso_49, (unsigned)exp.iso_49_ok,
                        (int)exp.iso_4a, (unsigned)exp.iso_4a_ok,
                        (int)exp.bk_8c4, (int)exp.bk_b2a, (unsigned)exp.bk_mask);
            }
            if (exp.lens_mask != 0u &&
                (!ctx->lens_logged ||
                 ctx->last_lens_mask != exp.lens_mask ||
                 ctx->last_lens_id != exp.lens_id ||
                 ctx->last_lens_type != exp.lens_type ||
                 ctx->last_lens_ring != exp.lens_ring)) {
                ctx->lens_logged = true;
                ctx->last_lens_mask = exp.lens_mask;
                ctx->last_lens_id = exp.lens_id;
                ctx->last_lens_type = exp.lens_type;
                ctx->last_lens_ring = exp.lens_ring;
                mp_logf(ctx, "[lens_id] mask=0x%x id=%d type=%d ring=%d",
                        (unsigned)exp.lens_mask, (int)exp.lens_id,
                        (int)exp.lens_type, (int)exp.lens_ring);
            }
            /* Track live manual changes only when fully settled (never during PP switch or restore). */
            if (core_valid && ctx->exp_phase == ZVP_EXP_IDLE && !ctx->pp_switch_pending &&
                ctx->observed_mode != ZVP_MODE_PRESET_CAM_UNKNOWN &&
                ctx->stable_mode == ctx->observed_mode) {
                if (ctx->stable_mode == ZVP_MODE_PRESET_CAM_MOVIE) {
                    exp_capture_slot(&ctx->exp_cfg.movie, &exp);
                } else if (ctx->stable_mode == ZVP_MODE_PRESET_CAM_STILL) {
                    exp_capture_slot(&ctx->exp_cfg.still, &exp);
                }
            }
            if (ctx->exp_phase != ZVP_EXP_IDLE) {
                exp_step_restore(ctx, &exp, core_valid, now_ms);
            }
        }
    }

    /* Promote observed mode -> stable mode once debounce elapses. */
    if (ctx->observed_mode != ZVP_MODE_PRESET_CAM_UNKNOWN &&
        ctx->stable_mode != ctx->observed_mode &&
        now_ms >= ctx->mode_change_ms &&
        (now_ms - ctx->mode_change_ms) >= ZVP_MODE_PRESET_DEBOUNCE_MS) {
        ctx->stable_mode = ctx->observed_mode;
        changed = true;
    }

    /* Execute debounced auto-PP switch in standby (only when ObjCamera is awake & ready). */
    if (ctx->pp_switch_pending && can_touch_pp && cam_ready && ctx->cfg.auto_pp_enabled &&
        now_ms >= ctx->pp_next_try_ms) {
        if (!ctx->ops.apply_pp || !ctx->ops.read_pp) {
            ctx->pp_switch_pending = false;
        } else if (ctx->current_pp == ctx->pp_target) {
            ctx->pp_switch_pending = false;
            ctx->pp_retries = 0u;
            mp_logf(ctx, "[mode_preset] auto-PP matched mode=%d pp=%d",
                     (int)ctx->stable_mode, ctx->pp_target);
        } else if (ctx->pp_retries >= ZVP_MODE_PRESET_MAX_RETRIES) {
            ctx->pp_switch_pending = false;
            mp_logf(ctx, "[mode_preset] auto-PP gave up mode=%d want=%d got=%d (FW2.02 sig?)",
                     (int)ctx->stable_mode, ctx->pp_target, ctx->current_pp);
            set_notice(ctx, now_ms, "PP API N/A (FW?)", 2000u);
        } else {
            ctx->pp_retries++;
            bool ok = ctx->ops.apply_pp(ctx->pp_target);
            int rb = -1;
            if (ok && ctx->ops.read_pp(&rb) && rb == ctx->pp_target) {
                ctx->current_pp = rb;
                ctx->pp_switch_pending = false;
                ctx->pp_retries = 0u;
                mp_logf(ctx, "[mode_preset] auto-PP applied mode=%d pp=%d",
                         (int)ctx->stable_mode, rb);
                changed = true;
            } else {
                ctx->pp_next_try_ms = now_ms + ZVP_MODE_PRESET_RETRY_MS;
                mp_logf(ctx, "[mode_preset] auto-PP retry %u/%u mode=%d want=%d ok=%d rb=%d",
                         (unsigned)ctx->pp_retries, (unsigned)ZVP_MODE_PRESET_MAX_RETRIES,
                         (int)ctx->stable_mode, ctx->pp_target, ok ? 1 : 0, rb);
            }
        }
    }

    refresh_pill_cache(ctx, now_ms, &changed);
    ctx->pill_dirty = false;
    return changed;
}

int zvp_mode_preset_toggle_hq_slow(zvp_mode_preset_ctx_t *ctx, uint64_t now_ms)
{
    if (!ctx || !ctx->initialized) {
        return -EINVAL;
    }
    if (ctx->is_recording) {
        mp_logf(ctx, "[mode_preset] pill toggle ignored: recording");
        return -EBUSY;
    }
    if (ctx->observed_mode != ZVP_MODE_PRESET_CAM_MOVIE &&
        ctx->stable_mode != ZVP_MODE_PRESET_CAM_MOVIE) {
        return -EPERM;
    }

    bool next_slow = (ctx->cfg.slow_active == 0u);
    int rc = 0;
    if (ctx->ops.apply_video_mode) {
        rc = ctx->ops.apply_video_mode(next_slow,
                                       (zvp_mode_preset_hq_t)ctx->cfg.hq_preset,
                                       ctx->tv_known ? ctx->is_ntsc : false);
    }
    if (rc == -ENOTSUP) {
        /* Safe refusal: keep camera hires & Backup untouched and show concise notice. */
        if (!next_slow && ctx->movie_info.valid && !ctx->movie_info.is_4k) {
            set_notice(ctx, now_ms, "Set 4K mode first", 2200u);
        } else {
            ctx->cfg.slow_active = next_slow ? 1u : 0u;
            zvp_mode_preset_finalize(&ctx->cfg);
            set_notice(ctx, now_ms, next_slow ? "SLOW: set HD 50p" : "HQ: set 4K 25p", 2200u);
        }
        mp_logf(ctx, "[mode_preset] pill toggle refused (-ENOTSUP) slow=%d is_4k=%d",
                next_slow ? 1 : 0, ctx->movie_info.is_4k ? 1 : 0);
        return rc;
    }
    if (rc != 0) {
        set_notice(ctx, now_ms, "Switch failed", 1800u);
        mp_logf(ctx, "[mode_preset] pill toggle failed slow=%d rc=%d", next_slow ? 1 : 0, rc);
        return rc;
    }

    ctx->cfg.slow_active = next_slow ? 1u : 0u;
    zvp_mode_preset_finalize(&ctx->cfg);
    mp_logf(ctx, "[mode_preset] pill toggle -> %s (ntsc=%d)",
             next_slow ? "SLOW" : "HQ", ctx->is_ntsc ? 1 : 0);
    refresh_pill_cache(ctx, now_ms, NULL);
    return 0;
}
