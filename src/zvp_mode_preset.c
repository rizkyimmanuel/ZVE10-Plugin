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
    char buf[160];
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

void zvp_mode_preset_init(zvp_mode_preset_ctx_t *ctx, const zvp_mode_preset_ops_t *ops)
{
    if (!ctx) {
        return;
    }
    memset(ctx, 0, sizeof(*ctx));
    zvp_mode_preset_defaults(&ctx->cfg);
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

static void pp_label_str(int pp, char *buf, size_t cap)
{
    if (pp < 0) {
        snprintf(buf, cap, "PP--");
    } else if (pp == 0) {
        snprintf(buf, cap, "PP OFF");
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
        bool ntsc = ctx->tv_known ? ctx->is_ntsc : false;
        const char *fps = ctx->cfg.slow_active ? (ntsc ? "60p" : "50p")
                                               : (ntsc ? "30p" : "25p");
        const char *res = ctx->cfg.slow_active
                              ? "SLOW"
                              : ((ctx->cfg.hq_preset == (uint8_t)ZVP_MODE_PRESET_HQ_1080_150M)
                                     ? "HQ 1080"
                                     : "HQ 4K");
        if (ctx->is_recording) {
            snprintf(out_text, cap, "REC %s %s · %s", res, fps, pp_str);
            if (out_tone) *out_tone = ZVP_MODE_PILL_TONE_REC;
        } else {
            snprintf(out_text, cap, "%s %s · %s", res, fps, pp_str);
            if (out_tone) {
                *out_tone = ctx->cfg.slow_active ? ZVP_MODE_PILL_TONE_SLOW
                                                 : ZVP_MODE_PILL_TONE_HQ;
            }
        }
        return;
    }

    snprintf(out_text, cap, "PHOTO · %s", pp_str);
    if (out_tone) {
        *out_tone = (ctx->current_pp > 0 && ctx->cfg.auto_pp_enabled)
                        ? ZVP_MODE_PILL_TONE_WARN
                        : ZVP_MODE_PILL_TONE_PHOTO;
    }
}

bool zvp_mode_preset_tick(zvp_mode_preset_ctx_t *ctx, uint64_t now_ms)
{
    if (!ctx || !ctx->initialized) {
        return false;
    }

    bool changed = false;
    if (ctx->notice_until_ms != 0u && now_ms >= ctx->notice_until_ms) {
        ctx->notice_until_ms = 0u;
        ctx->notice_text[0] = '\0';
        changed = true;
    }

    if (ctx->last_poll_ms != 0u && now_ms >= ctx->last_poll_ms &&
        (now_ms - ctx->last_poll_ms) < ZVP_MODE_PRESET_POLL_MS) {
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
    if (ctx->ops.read_shoot_flags &&
        ctx->ops.read_shoot_flags(&movie_mode, &recording, &menu_open, &playback)) {
        ctx->is_recording = recording;
        ctx->in_camera_menu = menu_open;
        ctx->in_playback = playback;

        zvp_mode_preset_cam_t cur = movie_mode ? ZVP_MODE_PRESET_CAM_MOVIE
                                                : ZVP_MODE_PRESET_CAM_STILL;
        if (cur != ctx->observed_mode) {
            zvp_mode_preset_cam_t prev = ctx->observed_mode;
            ctx->observed_mode = cur;
            ctx->mode_change_ms = now_ms;
            /* Save user's last PP of the mode we are leaving (if we already read it). */
            if (prev == ZVP_MODE_PRESET_CAM_MOVIE && ctx->current_pp >= 0) {
                ctx->cfg.last_movie_pp = clamp_pp(ctx->current_pp);
                zvp_mode_preset_finalize(&ctx->cfg);
            } else if (prev == ZVP_MODE_PRESET_CAM_STILL && ctx->current_pp >= 0) {
                ctx->cfg.last_still_pp = clamp_pp(ctx->current_pp);
                zvp_mode_preset_finalize(&ctx->cfg);
            }
            if (prev != ZVP_MODE_PRESET_CAM_UNKNOWN) {
                ctx->pp_switch_pending = (ctx->cfg.auto_pp_enabled != 0u);
                ctx->pp_target = (cur == ZVP_MODE_PRESET_CAM_MOVIE)
                                     ? (int)ctx->cfg.last_movie_pp
                                     : (int)ctx->cfg.last_still_pp;
                ctx->pp_retries = 0u;
                ctx->pp_next_try_ms = now_ms + ZVP_MODE_PRESET_DEBOUNCE_MS;
            }
            changed = true;
        }
    }

    bool can_touch_pp = !ctx->is_recording && !ctx->in_camera_menu && !ctx->in_playback;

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

    /* Promote observed mode -> stable mode once debounce elapses. */
    if (ctx->observed_mode != ZVP_MODE_PRESET_CAM_UNKNOWN &&
        ctx->stable_mode != ctx->observed_mode &&
        now_ms >= ctx->mode_change_ms &&
        (now_ms - ctx->mode_change_ms) >= ZVP_MODE_PRESET_DEBOUNCE_MS) {
        ctx->stable_mode = ctx->observed_mode;
        changed = true;
    }

    /* Execute debounced auto-PP switch in standby. */
    if (ctx->pp_switch_pending && can_touch_pp && ctx->cfg.auto_pp_enabled &&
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
        /* PAL safety guard: still update the user's HQ/SLOW hires state reminder,
         * and prompt clearly to verify/set 25p or 50p on camera until PAL bytes are verified. */
        ctx->cfg.slow_active = next_slow ? 1u : 0u;
        zvp_mode_preset_finalize(&ctx->cfg);
        set_notice(ctx, now_ms, next_slow ? "SLOW: set HD 50p" : "HQ: set 4K 25p", 2400u);
        mp_logf(ctx, "[mode_preset] pill toggle PAL manual prompt slow=%d", next_slow ? 1 : 0);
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
