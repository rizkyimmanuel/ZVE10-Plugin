#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "zvp_core.h"
#include "zvp_mode_preset.h"

typedef struct mock_cam {
    bool movie_mode;
    bool recording;
    bool menu_open;
    bool playback;
    bool is_ntsc;
    int  pp;
    int  pp_apply_calls;
    bool pp_apply_ok;
    int  mode_apply_calls;
    int  mode_apply_rc;
    bool last_to_slow;
    zvp_mode_preset_hq_t last_hq_preset;
    zvp_mode_preset_movie_info_t movie_info;
    zvp_exp_telemetry_t exp_info;
    int  exp_read_calls;
    int  iso_apply_calls;
    int  ap_step_calls;
    int  ss_step_calls;
    int  exp_save_calls;
    int  ap_idx;
    int  ss_idx;
    int  ap_real_sign;   /* +1: delta=+1 raises F#, -1: delta=+1 lowers F# */
    int  ss_real_sign;   /* +1: delta=+1 lengthens time, -1: delta=+1 shortens time */
    bool ap_locked;
    bool ss_locked;
    bool sim_exp;
    int  log_calls;
    char last_log[224];
} mock_cam_t;

static const int32_t k_mock_ap[16] = {
    140, 160, 180, 200, 220, 250, 280, 320,
    350, 400, 450, 500, 560, 630, 710, 800
};
static const int32_t k_mock_ss_n[10] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
static const int32_t k_mock_ss_d[10] = { 500, 400, 320, 250, 200, 160, 125, 100, 80, 4 };

static mock_cam_t g_cam;

static bool mock_read_flags(bool *m, bool *r, bool *menu, bool *pb)
{
    *m = g_cam.movie_mode;
    *r = g_cam.recording;
    *menu = g_cam.menu_open;
    *pb = g_cam.playback;
    return true;
}

static bool mock_read_pp(int *out_pp)
{
    *out_pp = g_cam.pp;
    return true;
}

static bool mock_apply_pp(int pp)
{
    g_cam.pp_apply_calls++;
    if (!g_cam.pp_apply_ok) {
        return false;
    }
    g_cam.pp = pp;
    return true;
}

static bool mock_read_tv(bool *out_ntsc)
{
    *out_ntsc = g_cam.is_ntsc;
    return true;
}

static bool mock_read_movie_info(zvp_mode_preset_movie_info_t *out_info)
{
    if (!g_cam.movie_info.valid) {
        return false;
    }
    *out_info = g_cam.movie_info;
    return true;
}

static bool mock_read_exp(zvp_exp_telemetry_t *out_exp)
{
    g_cam.exp_read_calls++;
    if (g_cam.sim_exp) {
        g_cam.exp_info.exp_mode = 4;
        g_cam.exp_info.ap_mask = 0x1fu;
        g_cam.exp_info.ap_vals[0] = k_mock_ap[g_cam.ap_idx];
        g_cam.exp_info.ap_vals[1] = 140;
        g_cam.exp_info.ap_vals[2] = 800;
        g_cam.exp_info.ss_mask = 0x3fu;
        g_cam.exp_info.ss_vals[0] = k_mock_ss_n[g_cam.ss_idx];
        g_cam.exp_info.ss_vals[1] = k_mock_ss_d[g_cam.ss_idx];
        g_cam.exp_info.ss_vals[2] = 1;
        g_cam.exp_info.ss_vals[3] = 4000;
        g_cam.exp_info.ss_vals[4] = g_cam.movie_mode ? 1 : 30;
        g_cam.exp_info.ss_vals[5] = g_cam.movie_mode ? 4 : 1;
        g_cam.exp_info.iso_mask = 0x3fu;
        g_cam.exp_info.iso_vals[0] = 11;
        g_cam.exp_info.iso_vals[1] = 29;
        g_cam.exp_info.iso_vals[3] = (g_cam.pp == 7) ? 18 : 11;
        g_cam.exp_info.iso_vals[4] = 29;
        g_cam.exp_info.iso_vals[5] = 1;
        g_cam.exp_info.iso_49_ok = 1u;
        g_cam.exp_info.iso_49 = (g_cam.pp == 7) ? 11 : 0;
        if (g_cam.exp_info.iso_vals[2] < g_cam.exp_info.iso_vals[3]) {
            g_cam.exp_info.iso_vals[2] = g_cam.exp_info.iso_vals[3];
        }
    }
    *out_exp = g_cam.exp_info;
    return true;
}

static bool mock_apply_iso(int iso_idx)
{
    g_cam.iso_apply_calls++;
    int min_iso = (g_cam.pp == 7) ? 18 : 11;
    if (iso_idx < min_iso) iso_idx = min_iso;
    if (iso_idx > 29) iso_idx = 29;
    g_cam.exp_info.iso_vals[2] = iso_idx;
    return true;
}

static bool mock_step_ap(int delta)
{
    g_cam.ap_step_calls++;
    if (g_cam.ap_locked) return true;
    int move = delta * (g_cam.ap_real_sign ? g_cam.ap_real_sign : 1);
    int next = g_cam.ap_idx + move;
    if (next < 0) next = 0;
    if (next > 15) next = 15;
    g_cam.ap_idx = next;
    return true;
}

static bool mock_step_ss(int delta)
{
    g_cam.ss_step_calls++;
    if (g_cam.ss_locked) return true;
    int move = delta * (g_cam.ss_real_sign ? g_cam.ss_real_sign : 1);
    int next = g_cam.ss_idx + move;
    if (next < 0) next = 0;
    if (next > 9) next = 9;
    g_cam.ss_idx = next;
    return true;
}

static void mock_save_exp_cfg(void)
{
    g_cam.exp_save_calls++;
}

static void mock_log_msg(const char *msg)
{
    g_cam.log_calls++;
    snprintf(g_cam.last_log, sizeof(g_cam.last_log), "%s", msg ? msg : "");
}

static int mock_apply_video_mode(bool to_slow, zvp_mode_preset_hq_t hq_preset, bool is_ntsc)
{
    (void)is_ntsc;
    g_cam.mode_apply_calls++;
    g_cam.last_to_slow = to_slow;
    g_cam.last_hq_preset = hq_preset;
    return g_cam.mode_apply_rc;
}

static void reset_mock(bool is_ntsc)
{
    memset(&g_cam, 0, sizeof(g_cam));
    g_cam.is_ntsc = is_ntsc;
    g_cam.pp_apply_ok = true;
    /* Default awake ObjCamera telemetry so standard tests run normally. */
    g_cam.exp_info.exp_mode = 4;
    g_cam.exp_info.ap_mask = 0x1fu;
    g_cam.exp_info.ss_mask = 0x3fu;
    g_cam.exp_info.iso_mask = 0x3fu;
}

static zvp_mode_preset_ops_t make_ops(void)
{
    zvp_mode_preset_ops_t ops;
    memset(&ops, 0, sizeof(ops));
    ops.read_shoot_flags = mock_read_flags;
    ops.read_pp = mock_read_pp;
    ops.apply_pp = mock_apply_pp;
    ops.read_tv_is_ntsc = mock_read_tv;
    ops.read_movie_info = mock_read_movie_info;
    ops.read_exp = mock_read_exp;
    ops.apply_iso = mock_apply_iso;
    ops.step_ap = mock_step_ap;
    ops.step_ss = mock_step_ss;
    ops.save_exp_cfg = mock_save_exp_cfg;
    ops.apply_video_mode = mock_apply_video_mode;
    ops.log_msg = mock_log_msg;
    return ops;
}

static void test_cfg_crc_roundtrip(void)
{
    zvp_mode_preset_cfg_t cfg;
    zvp_mode_preset_defaults(&cfg);
    assert(zvp_mode_preset_validate(&cfg, sizeof(cfg)));
    assert(cfg.last_movie_pp == 7);
    assert(cfg.last_still_pp == 0);
    assert(cfg.auto_pp_enabled == 1u);
    assert(cfg.pill_enabled == 1u);

    cfg.last_movie_pp = 8;
    assert(!zvp_mode_preset_validate(&cfg, sizeof(cfg)));
    zvp_mode_preset_finalize(&cfg);
    assert(zvp_mode_preset_validate(&cfg, sizeof(cfg)));
}

static void test_auto_pp_still_movie_debounce(void)
{
    reset_mock(false); /* PAL */
    zvp_mode_preset_ctx_t ctx;
    zvp_mode_preset_ops_t ops = make_ops();
    zvp_mode_preset_init(&ctx, &ops);

    /* Boot in Still with PP OFF */
    g_cam.movie_mode = false;
    g_cam.pp = 0;
    zvp_mode_preset_tick(&ctx, 100u);
    zvp_mode_preset_tick(&ctx, 750u);
    assert(ctx.stable_mode == ZVP_MODE_PRESET_CAM_STILL);
    assert(g_cam.pp_apply_calls == 0);

    /* Switch to Movie -> debounced (250ms) -> auto-restores PP7 */
    g_cam.movie_mode = true;
    zvp_mode_preset_tick(&ctx, 1300u);
    assert(g_cam.pp_apply_calls == 0); /* Still within 250ms debounce */
    zvp_mode_preset_tick(&ctx, 1500u);
    assert(g_cam.pp_apply_calls == 0);
    zvp_mode_preset_tick(&ctx, 1600u);
    assert(g_cam.pp_apply_calls == 1);
    assert(g_cam.pp == 7);

    /* User manually changes Movie PP to PP8 */
    g_cam.pp = 8;
    zvp_mode_preset_tick(&ctx, 3000u);
    assert(ctx.cfg.last_movie_pp == 8);

    /* Switch back to Still -> auto-restores PP OFF and keeps Movie PP8 */
    g_cam.movie_mode = false;
    zvp_mode_preset_tick(&ctx, 3600u);
    zvp_mode_preset_tick(&ctx, 4300u);
    assert(g_cam.pp == 0);
    assert(ctx.cfg.last_movie_pp == 8);
    assert(g_cam.pp_apply_calls == 2);

    /* Switch back to Movie -> restores PP8 */
    g_cam.movie_mode = true;
    zvp_mode_preset_tick(&ctx, 4900u);
    zvp_mode_preset_tick(&ctx, 5600u);
    assert(g_cam.pp == 8);
    assert(g_cam.pp_apply_calls == 3);
}

static void test_blocked_while_recording_and_menu(void)
{
    reset_mock(false);
    zvp_mode_preset_ctx_t ctx;
    zvp_mode_preset_ops_t ops = make_ops();
    zvp_mode_preset_init(&ctx, &ops);

    g_cam.movie_mode = true;
    g_cam.pp = 7;
    zvp_mode_preset_tick(&ctx, 100u);
    zvp_mode_preset_tick(&ctx, 800u);

    g_cam.recording = true;
    zvp_mode_preset_tick(&ctx, 1400u);
    assert(zvp_mode_preset_toggle_hq_slow(&ctx, 1450u) == -EBUSY);
    assert(g_cam.mode_apply_calls == 0);

    char txt[40];
    zvp_mode_pill_tone_t tone;
    zvp_mode_preset_format_pill(&ctx, 1450u, txt, sizeof(txt), &tone);
    assert(tone == ZVP_MODE_PILL_TONE_REC);
    assert(strstr(txt, "REC") != NULL);
}

static void test_pill_toggle_pal_and_ntsc(void)
{
    reset_mock(false); /* PAL */
    g_cam.mode_apply_rc = -ENOTSUP;
    zvp_mode_preset_ctx_t ctx;
    zvp_mode_preset_ops_t ops = make_ops();
    zvp_mode_preset_init(&ctx, &ops);

    g_cam.movie_mode = true;
    g_cam.pp = 7;
    zvp_mode_preset_tick(&ctx, 100u);
    zvp_mode_preset_tick(&ctx, 800u);

    char txt[40];
    zvp_mode_pill_tone_t tone;
    zvp_mode_preset_format_pill(&ctx, 800u, txt, sizeof(txt), &tone);
    assert(tone == ZVP_MODE_PILL_TONE_HQ);
    assert(strcmp(txt, "HQ 30p | PP7") == 0 || strcmp(txt, "HQ 25p | PP7") == 0);

    /* PAL returns -ENOTSUP and displays clear manual prompt */
    assert(zvp_mode_preset_toggle_hq_slow(&ctx, 1500u) == -ENOTSUP);
    assert(ctx.cfg.slow_active == 1u);
    zvp_mode_preset_format_pill(&ctx, 1600u, txt, sizeof(txt), &tone);
    assert(strcmp(txt, "SLOW: set HD 50p") == 0);
    /* After notice expires, steady SLOW 50p pill displays */
    zvp_mode_preset_format_pill(&ctx, 4000u, txt, sizeof(txt), &tone);
    assert(tone == ZVP_MODE_PILL_TONE_SLOW);
    assert(strcmp(txt, "SLOW 50p | PP7") == 0);

    /* Real camera movie_info: HD 50p stock must NEVER show HQ 4K 25p */
    g_cam.movie_info.valid = true;
    g_cam.movie_info.is_4k = false;
    g_cam.movie_info.hires_active = false;
    g_cam.movie_info.fps_num = 50u;
    zvp_mode_preset_tick(&ctx, 5600u);
    zvp_mode_preset_format_pill(&ctx, 5600u, txt, sizeof(txt), &tone);
    assert(tone == ZVP_MODE_PILL_TONE_SLOW);
    assert(strcmp(txt, "HD 50p | PP7") == 0);

    /* Unknown raw HD fps (e.g. before PAL 50p byte table): shows truthful "HD | PP7", never fakes 4K/25p */
    g_cam.movie_info.fps_num = 0u;
    g_cam.movie_info.raw_fps_sec = 9u;
    zvp_mode_preset_tick(&ctx, 7200u);
    zvp_mode_preset_format_pill(&ctx, 7200u, txt, sizeof(txt), &tone);
    assert(strcmp(txt, "HD | PP7") == 0);

    /* NTSC succeeds cleanly */
    reset_mock(true);
    zvp_mode_preset_init(&ctx, &ops);
    g_cam.movie_mode = true;
    g_cam.pp = 7;
    zvp_mode_preset_tick(&ctx, 100u);
    zvp_mode_preset_tick(&ctx, 800u);
    assert(zvp_mode_preset_toggle_hq_slow(&ctx, 1500u) == 0);
    assert(g_cam.last_to_slow == true);
    zvp_mode_preset_format_pill(&ctx, 1500u, txt, sizeof(txt), &tone);
    assert(strcmp(txt, "SLOW 60p | PP7") == 0);
}

static void test_retry_cap_when_pp_api_unavailable(void)
{
    reset_mock(false);
    g_cam.pp_apply_ok = false;
    zvp_mode_preset_ctx_t ctx;
    zvp_mode_preset_ops_t ops = make_ops();
    zvp_mode_preset_init(&ctx, &ops);

    g_cam.movie_mode = false;
    g_cam.pp = 0;
    zvp_mode_preset_tick(&ctx, 100u);
    zvp_mode_preset_tick(&ctx, 800u);

    g_cam.movie_mode = true;
    zvp_mode_preset_tick(&ctx, 1400u);
    zvp_mode_preset_tick(&ctx, 2100u);
    zvp_mode_preset_tick(&ctx, 2800u);
    zvp_mode_preset_tick(&ctx, 3500u);
    zvp_mode_preset_tick(&ctx, 4200u);
    assert(g_cam.pp_apply_calls == ZVP_MODE_PRESET_MAX_RETRIES);
    assert(!ctx.pp_switch_pending);
}

static void test_wider_left_edge_swipe(void)
{
    zvp_input_state_t st;
    zvp_input_init(&st, 0x00010000u);
    /* Start at x=64 (previously missed x<=48!), swipe right with slight diagonal */
    uint32_t a1 = zvp_input_process_touch(&st, 64, 240, true);
    assert((a1 & ZVP_ACT_CONSUME_SYS) != 0u);
    uint32_t a2 = zvp_input_process_touch(&st, 104, 260, true);
    assert((a2 & ZVP_ACT_OPEN_LUT_DRAWER) != 0u);
}

static void test_playback_and_resume_dirty_flags(void)
{
    reset_mock(false);
    zvp_mode_preset_ctx_t ctx;
    zvp_mode_preset_ops_t ops = make_ops();
    zvp_mode_preset_init(&ctx, &ops);

    g_cam.movie_mode = true;
    g_cam.pp = 7;
    assert(zvp_mode_preset_tick(&ctx, 100u));
    assert(zvp_mode_preset_tick(&ctx, 800u));
    /* Steady state: no changes */
    assert(!zvp_mode_preset_tick(&ctx, 1400u));

    /* Entering playback must report changed=true so UI hides pill */
    g_cam.playback = true;
    assert(zvp_mode_preset_tick(&ctx, 2000u));
    assert(ctx.in_playback);

    /* Leaving playback must report changed=true so UI restores pill */
    g_cam.playback = false;
    assert(zvp_mode_preset_tick(&ctx, 2600u));
    assert(!ctx.in_playback);

    /* Power-key / sleep-wake resume clears playback/menu & forces dirty tick */
    g_cam.playback = true;
    assert(zvp_mode_preset_tick(&ctx, 3200u));
    g_cam.playback = false;
    zvp_mode_preset_on_resume(&ctx);
    assert(!ctx.in_playback);
    assert(ctx.pill_dirty);
    assert(zvp_mode_preset_tick(&ctx, 3300u));
}

static void test_exp_probe_throttled_and_deduped(void)
{
    reset_mock(false);
    zvp_mode_preset_ctx_t ctx;
    zvp_mode_preset_ops_t ops = make_ops();
    zvp_mode_preset_init(&ctx, &ops);

    g_cam.movie_mode = false;
    g_cam.pp = 0;
    g_cam.exp_info.exp_mode = 4;
    g_cam.exp_info.ap_mask = 0x7u;
    g_cam.exp_info.ap_vals[0] = 350;
    g_cam.exp_info.ss_mask = 0x3u;
    g_cam.exp_info.ss_vals[0] = 1;
    g_cam.exp_info.ss_vals[1] = 250;

    zvp_mode_preset_tick(&ctx, 100u);
    assert(g_cam.exp_read_calls == 1);
    int logs_after_first = g_cam.log_calls;
    assert(logs_after_first >= 2); /* [exp_probe] + [exp_iso] */

    /* Within 1000ms throttle -> no extra read */
    zvp_mode_preset_tick(&ctx, 650u);
    assert(g_cam.exp_read_calls == 1);

    /* Past 1000ms, unchanged -> reads once, does NOT spam logs */
    zvp_mode_preset_tick(&ctx, 1200u);
    assert(g_cam.exp_read_calls == 2);
    assert(g_cam.log_calls == logs_after_first);

    /* Blocked while recording */
    g_cam.recording = true;
    g_cam.exp_info.ss_vals[1] = 50;
    zvp_mode_preset_tick(&ctx, 2500u);
    assert(g_cam.exp_read_calls == 2);

    /* Back in standby -> detects change and logs again */
    g_cam.recording = false;
    zvp_mode_preset_tick(&ctx, 3100u);
    assert(g_cam.exp_read_calls == 3);
    assert(g_cam.log_calls == logs_after_first + 2);
    assert(ctx.exp_last.ss_vals[1] == 50);
}

static void test_exp_cfg_and_sentinel_reject(void)
{
    zvp_mode_exp_cfg_t cfg;
    zvp_mode_exp_defaults(&cfg);
    assert(cfg.enabled == 0u);
    assert(zvp_mode_exp_validate(&cfg, sizeof(cfg)));
    cfg.enabled = 1u;
    assert(!zvp_mode_exp_validate(&cfg, sizeof(cfg)));
    zvp_mode_exp_finalize(&cfg);
    assert(zvp_mode_exp_validate(&cfg, sizeof(cfg)));

    zvp_exp_telemetry_t e;
    memset(&e, 0, sizeof(e));
    assert(!zvp_exp_reading_is_valid(&e)); /* em=0 */

    e.exp_mode = 4;
    e.ap_mask = 0x1fu; e.ap_vals[0] = 0; e.ap_vals[1] = 100; e.ap_vals[2] = 100;
    e.ss_mask = 0x3fu; e.ss_vals[0] = 1; e.ss_vals[1] = 60; e.ss_vals[2] = 1; e.ss_vals[3] = 1; e.ss_vals[4] = 1; e.ss_vals[5] = 1;
    e.iso_mask = 0x3fu; e.iso_vals[2] = 42; e.iso_vals[3] = 42; e.iso_vals[4] = 42; e.iso_vals[5] = 0;
    e.iso_49_ok = 1u; e.iso_49 = 255;
    assert(!zvp_exp_reading_is_valid(&e)); /* boot/unplug sentinel */

    e.ap_vals[0] = 200; e.ap_vals[1] = 140; e.ap_vals[2] = 1600;
    e.ss_vals[1] = 100; e.ss_vals[3] = 4000; e.ss_vals[4] = 30;
    e.iso_vals[2] = 11; e.iso_vals[3] = 11; e.iso_vals[4] = 29; e.iso_vals[5] = 1; e.iso_49 = 0;
    assert(zvp_exp_reading_is_valid(&e));
}

static void test_auto_exp_still_movie_separate_with_pp_wait(void)
{
    reset_mock(false);
    g_cam.sim_exp = true;
    g_cam.ap_real_sign = 1;  /* Verified FW 2.02 polarity: +1 raises F#, -1 lengthens shutter */
    g_cam.ss_real_sign = -1;
    g_cam.movie_mode = false;
    g_cam.pp = 0;
    g_cam.ap_idx = 3; /* F2.0 */
    g_cam.ss_idx = 7; /* 1/100 */
    g_cam.exp_info.iso_vals[2] = 11; /* ISO 100 */

    zvp_mode_preset_ctx_t ctx;
    zvp_mode_preset_ops_t ops = make_ops();
    zvp_mode_preset_init(&ctx, &ops);

    uint64_t t = 100u;
    zvp_mode_preset_tick(&ctx, t); t += 400u;
    zvp_mode_preset_tick(&ctx, t);
    zvp_mode_preset_set_auto_exp(&ctx, true);
    assert(ctx.exp_cfg.still.valid == 1u);
    assert(ctx.exp_cfg.still.ap_x100 == 200);
    assert(ctx.exp_cfg.still.iso_idx == 11);

    /* Switch to Movie (PP7 lifts min ISO to 18) -> Still saved as F2.0, 1/100, ISO 100 */
    g_cam.movie_mode = true;
    t += 400u; zvp_mode_preset_tick(&ctx, t);
    t += 400u; zvp_mode_preset_tick(&ctx, t); /* Auto-PP sets PP7 */
    t += 1100u; zvp_mode_preset_tick(&ctx, t); /* Settled in Movie */
    assert(g_cam.pp == 7);
    assert(g_cam.exp_info.iso_vals[2] == 18); /* S-Log2 min ISO */

    /* User adjusts Movie to F5.6 (idx 12), 1/250 (idx 3), ISO 1250 (22) */
    g_cam.ap_idx = 12;
    g_cam.ss_idx = 3;
    g_cam.exp_info.iso_vals[2] = 22;
    t += 1100u; zvp_mode_preset_tick(&ctx, t);
    assert(ctx.exp_cfg.movie.ap_x100 == 560);
    assert(ctx.exp_cfg.movie.ss_den == 250);
    assert(ctx.exp_cfg.movie.iso_idx == 22);

    /* Return to Still -> parallel AP/SS burst + PP OFF -> ISO 100! */
    g_cam.movie_mode = false;
    for (int i = 0; i < 12; ++i) {
        t += 150u;
        zvp_mode_preset_tick(&ctx, t);
    }
    assert(g_cam.pp == 0);
    assert(g_cam.exp_info.iso_vals[2] == 11);
    assert(k_mock_ap[g_cam.ap_idx] == 200);
    assert(k_mock_ss_d[g_cam.ss_idx] == 100);
    assert(ctx.exp_phase == ZVP_EXP_IDLE);

    /* Go back to Movie -> parallel AP/SS burst + PP7 -> ISO 1250! */
    g_cam.movie_mode = true;
    for (int i = 0; i < 12; ++i) {
        t += 150u;
        zvp_mode_preset_tick(&ctx, t);
    }
    assert(g_cam.pp == 7);
    assert(g_cam.exp_info.iso_vals[2] == 22);
    assert(k_mock_ap[g_cam.ap_idx] == 560);
    assert(k_mock_ss_d[g_cam.ss_idx] == 250);
    assert(ctx.exp_phase == ZVP_EXP_IDLE);
}

static void test_auto_exp_stall_abort_and_safety_cancel(void)
{
    reset_mock(false);
    g_cam.sim_exp = true;
    g_cam.ap_real_sign = 1;
    g_cam.ss_real_sign = -1;
    g_cam.ap_locked = true; /* Simulate lens hitting aperture stop */
    g_cam.movie_mode = false;
    g_cam.pp = 0;
    g_cam.ap_idx = 8; /* F3.5 */
    g_cam.ss_idx = 7; /* 1/100 */
    g_cam.exp_info.iso_vals[2] = 11;

    zvp_mode_preset_ctx_t ctx;
    zvp_mode_preset_ops_t ops = make_ops();
    zvp_mode_preset_init(&ctx, &ops);

    zvp_mode_exp_cfg_t cfg;
    zvp_mode_exp_defaults(&cfg);
    cfg.enabled = 1u;
    cfg.still.valid = 1u; cfg.still.ap_x100 = 350; cfg.still.ss_num = 1; cfg.still.ss_den = 100; cfg.still.iso_idx = 11;
    cfg.movie.valid = 1u; cfg.movie.ap_x100 = 560; cfg.movie.ss_num = 1; cfg.movie.ss_den = 250; cfg.movie.iso_idx = 22;
    zvp_mode_exp_finalize(&cfg);
    zvp_mode_preset_load_exp_cfg(&ctx, &cfg);

    uint64_t t = 100u;
    zvp_mode_preset_tick(&ctx, t);
    t += 400u; zvp_mode_preset_tick(&ctx, t);
    g_cam.movie_mode = true;
    for (int i = 0; i < 12; ++i) {
        t += 150u;
        zvp_mode_preset_tick(&ctx, t);
    }
    /* Aperture burst hit locked stop and aborted cleanly without infinite retries; SS & ISO still restored! */
    assert(g_cam.ap_step_calls > 0 && g_cam.ap_step_calls <= ZVP_EXP_MAX_BURST_STEPS);
    assert(k_mock_ss_d[g_cam.ss_idx] == 250);
    assert(g_cam.exp_info.iso_vals[2] == 22);
    assert(ctx.exp_phase == ZVP_EXP_IDLE);

    /* Recording cancels restore immediately */
    g_cam.movie_mode = false;
    t += 600u; zvp_mode_preset_tick(&ctx, t);
    assert(ctx.exp_phase == ZVP_EXP_DEBOUNCE);
    g_cam.recording = true;
    t += 200u; zvp_mode_preset_tick(&ctx, t);
    assert(ctx.exp_phase == ZVP_EXP_IDLE);

    /* on_resume cancels restore immediately */
    g_cam.recording = false;
    g_cam.movie_mode = true;
    t += 600u; zvp_mode_preset_tick(&ctx, t);
    assert(ctx.exp_phase == ZVP_EXP_DEBOUNCE);
    zvp_mode_preset_on_resume(&ctx);
    assert(ctx.exp_phase == ZVP_EXP_IDLE);
}

static void test_auto_exp_manual_lens_and_rapid_switch_guard(void)
{
    /* 1. Rapid switch before PP/Exp finishes must NOT corrupt Still PP or Still exposure */
    reset_mock(true);
    g_cam.sim_exp = true;
    g_cam.ap_real_sign = 1;
    g_cam.ss_real_sign = -1;
    g_cam.movie_mode = true;
    g_cam.pp = 7;
    g_cam.ap_idx = 8;  /* F3.5 */
    g_cam.ss_idx = 4;  /* 1/50 */
    g_cam.exp_info.iso_vals[2] = 22;

    zvp_mode_preset_ctx_t ctx;
    zvp_mode_preset_ops_t ops = make_ops();
    zvp_mode_preset_init(&ctx, &ops);

    zvp_mode_exp_cfg_t cfg;
    zvp_mode_exp_defaults(&cfg);
    cfg.enabled = 1u;
    cfg.still.valid = 1u; cfg.still.ap_x100 = 200; cfg.still.ss_num = 1; cfg.still.ss_den = 160; cfg.still.iso_idx = 11;
    cfg.movie.valid = 1u; cfg.movie.ap_x100 = 350; cfg.movie.ss_num = 1; cfg.movie.ss_den = 50;  cfg.movie.iso_idx = 22;
    zvp_mode_exp_finalize(&cfg);
    zvp_mode_preset_load_exp_cfg(&ctx, &cfg);

    uint64_t t = 100u;
    zvp_mode_preset_tick(&ctx, t);
    t += 400u; zvp_mode_preset_tick(&ctx, t); /* Settled in Movie */
    /* Briefly flip to Still, then immediately flip back to Movie before debounce/PP finishes */
    g_cam.movie_mode = false;
    t += 400u; zvp_mode_preset_tick(&ctx, t);
    g_cam.movie_mode = true;
    t += 120u; zvp_mode_preset_tick(&ctx, t);
    assert(ctx.cfg.last_still_pp == 0);
    assert(ctx.exp_cfg.still.ap_x100 == 200);
    assert(ctx.exp_cfg.still.ss_den == 160);
    assert(ctx.exp_cfg.still.iso_idx == 11);

    /* 2. Manual lens (ap=0,100,100,100,100): Shutter & ISO still restore cleanly */
    g_cam.sim_exp = false;
    g_cam.exp_info.exp_mode = 4;
    g_cam.exp_info.ap_mask = 0x1fu;
    g_cam.exp_info.ap_vals[0] = 0;
    g_cam.exp_info.ap_vals[1] = 100;
    g_cam.exp_info.ap_vals[2] = 100;
    g_cam.exp_info.ss_mask = 0x3fu;
    g_cam.exp_info.ss_vals[0] = 1; g_cam.exp_info.ss_vals[1] = 50;
    g_cam.exp_info.ss_vals[2] = 1; g_cam.exp_info.ss_vals[3] = 4000;
    g_cam.exp_info.ss_vals[4] = 30; g_cam.exp_info.ss_vals[5] = 1;
    g_cam.exp_info.iso_mask = 0x3fu;
    g_cam.exp_info.iso_vals[2] = 22;
    g_cam.exp_info.iso_vals[3] = 11;
    g_cam.exp_info.iso_vals[4] = 29;
    g_cam.exp_info.iso_vals[5] = 1;

    g_cam.movie_mode = false;
    g_cam.ap_step_calls = 0;
    g_cam.ss_step_calls = 0;
    g_cam.iso_apply_calls = 0;
    for (int i = 0; i < 12; ++i) {
        t += 150u;
        zvp_mode_preset_tick(&ctx, t);
    }
    assert(g_cam.ap_step_calls == 0);   /* Never steps invalid manual-lens aperture */
    assert(g_cam.ss_step_calls > 0);    /* Shutter burst still fired */
    assert(g_cam.iso_apply_calls > 0);  /* ISO still applied */
}

static void test_sleep_wake_unready_objcamera_blocks_pp_apply(void)
{
    reset_mock(true);
    zvp_mode_preset_ctx_t ctx;
    zvp_mode_preset_ops_t ops = make_ops();
    zvp_mode_preset_init(&ctx, &ops);

    /* Settled in Movie mode with PP7 */
    g_cam.movie_mode = true;
    g_cam.pp = 7;
    uint64_t t = 100u;
    zvp_mode_preset_tick(&ctx, t);
    t += 500u; zvp_mode_preset_tick(&ctx, t);
    assert(ctx.stable_mode == ZVP_MODE_PRESET_CAM_MOVIE);
    assert(g_cam.pp_apply_calls == 0);

    /* Simulate sleep teardown / half-awake ObjCamera: mv=0, em=0, masks=0 */
    g_cam.movie_mode = false;
    g_cam.exp_info.exp_mode = 0;
    g_cam.exp_info.ap_mask = 0u;
    g_cam.exp_info.ss_mask = 0u;
    g_cam.exp_info.iso_mask = 0u;
    for (int i = 0; i < 6; ++i) {
        t += 400u;
        zvp_mode_preset_tick(&ctx, t);
    }
    assert(g_cam.pp_apply_calls == 0);
    assert(ctx.observed_mode == ZVP_MODE_PRESET_CAM_MOVIE);
    assert(!ctx.pp_switch_pending);

    /* Simulate mid-wake sentinel: em=0, iso_49=255 */
    g_cam.exp_info.ap_mask = 0x1fu;
    g_cam.exp_info.ss_mask = 0x3fu;
    g_cam.exp_info.iso_mask = 0x3fu;
    g_cam.exp_info.iso_49_ok = 1u;
    g_cam.exp_info.iso_49 = 255;
    t += 400u; zvp_mode_preset_tick(&ctx, t);
    assert(g_cam.pp_apply_calls == 0);

    /* Once ObjCamera finishes waking up (em=4, iso_49=0), real mode switch works normally */
    g_cam.exp_info.exp_mode = 4;
    g_cam.exp_info.iso_49 = 0;
    t += 400u; zvp_mode_preset_tick(&ctx, t);
    t += 400u; zvp_mode_preset_tick(&ctx, t);
    assert(g_cam.pp_apply_calls == 1);
    assert(g_cam.pp == 0);
}

int main(void)
{
    test_cfg_crc_roundtrip();
    test_auto_pp_still_movie_debounce();
    test_blocked_while_recording_and_menu();
    test_pill_toggle_pal_and_ntsc();
    test_retry_cap_when_pp_api_unavailable();
    test_wider_left_edge_swipe();
    test_playback_and_resume_dirty_flags();
    test_exp_probe_throttled_and_deduped();
    test_exp_cfg_and_sentinel_reject();
    test_auto_exp_still_movie_separate_with_pp_wait();
    test_auto_exp_stall_abort_and_safety_cancel();
    test_auto_exp_manual_lens_and_rapid_switch_guard();
    test_sleep_wake_unready_objcamera_blocks_pp_apply();
    printf("test_zvp_mode_preset: ALL PASSED\n");
    return 0;
}
