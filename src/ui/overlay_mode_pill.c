#include "zvp_ui_internal.h"
#if ZVP_FEAT_MODE_PRESET
#include "zvp_mode_preset.h"

typedef struct zvp_mpill_ui {
    lv_obj_t *pill_btn;
    lv_obj_t *lbl_text;
    int32_t   last_y;
    int       last_tone;
    bool      shown;
} zvp_mpill_ui_t;

static zvp_mpill_ui_t s_mpill;

static void on_mpill_clicked(lv_event_t *e)
{
    (void)e;
    zvp_runtime_t *rt = zvp_runtime_get();
    if (!rt) {
        return;
    }
    (void)zvp_mode_preset_toggle_hq_slow(&rt->mode_preset, zvp_monotonic_ms());
    zvp_runtime_save_mode_preset();
    zvp_ui_overlay_mode_pill_refresh(&rt->ui, rt);
}

static void mpill_apply_tone(zvp_mode_pill_tone_t tone)
{
    if (!s_mpill.pill_btn || !s_mpill.lbl_text || s_mpill.last_tone == (int)tone) {
        return;
    }
    s_mpill.last_tone = (int)tone;
    lv_color_t bg = ZVP_COLOR_M1_CANVAS;
    lv_color_t bd = ZVP_COLOR_M1_BORDER;
    lv_color_t fg = ZVP_COLOR_WHITE;
    switch (tone) {
    case ZVP_MODE_PILL_TONE_HQ:
        bg = ZVP_COLOR_TONE_GREEN_BG;
        bd = ZVP_COLOR_EDIT_GREEN;
        fg = ZVP_COLOR_WHITE;
        break;
    case ZVP_MODE_PILL_TONE_SLOW:
    case ZVP_MODE_PILL_TONE_WARN:
        bg = ZVP_COLOR_TONE_AMBER_BG;
        bd = ZVP_COLOR_FOCUS_AMBER;
        fg = ZVP_COLOR_FOCUS_AMBER;
        break;
    case ZVP_MODE_PILL_TONE_REC:
        bg = ZVP_COLOR_TONE_RED_BG;
        bd = ZVP_COLOR_DANGER_RED;
        fg = ZVP_COLOR_WHITE;
        break;
    case ZVP_MODE_PILL_TONE_PHOTO:
    default:
        bg = ZVP_COLOR_M1_CANVAS;
        bd = ZVP_COLOR_M1_BORDER;
        fg = ZVP_COLOR_TEXT_SUB;
        break;
    }
    zvp_ui_set_bg_color_if_changed(s_mpill.pill_btn, bg);
    zvp_ui_set_border_color_if_changed(s_mpill.pill_btn, bd);
    zvp_ui_set_text_color_if_changed(s_mpill.lbl_text, fg);
}

void zvp_ui_overlay_mode_pill_build(zvp_ui_t *ui, lv_obj_t *scr)
{
    (void)ui;
    memset(&s_mpill, 0, sizeof(s_mpill));
    s_mpill.last_tone = -1;
    s_mpill.last_y = -1;

    s_mpill.pill_btn = lv_button_create(scr);
    lv_obj_set_pos(s_mpill.pill_btn, ZVP_MODE_PILL_X, ZVP_MODE_PILL_Y);
    lv_obj_set_size(s_mpill.pill_btn, ZVP_MODE_PILL_W, ZVP_MODE_PILL_H);
    lv_obj_set_style_bg_color(s_mpill.pill_btn, ZVP_COLOR_M1_CANVAS, 0);
    lv_obj_set_style_bg_opa(s_mpill.pill_btn, 180u, 0);
    lv_obj_set_style_border_color(s_mpill.pill_btn, ZVP_COLOR_M1_BORDER, 0);
    lv_obj_set_style_border_width(s_mpill.pill_btn, 1, 0);
    lv_obj_set_style_radius(s_mpill.pill_btn, 4, 0);
    lv_obj_set_style_pad_all(s_mpill.pill_btn, 0, 0);
    lv_obj_set_style_shadow_width(s_mpill.pill_btn, 0, 0);
    lv_obj_clear_flag(s_mpill.pill_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_mpill.pill_btn, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(s_mpill.pill_btn, on_mpill_clicked, LV_EVENT_CLICKED, NULL);

    s_mpill.lbl_text = zvp_ui_make_label(s_mpill.pill_btn, "PHOTO | PP--",
                                         &lv_font_montserrat_12, ZVP_COLOR_WHITE);
    lv_obj_center(s_mpill.lbl_text);
    lv_label_set_long_mode(s_mpill.lbl_text, LV_LABEL_LONG_CLIP);
}

void zvp_ui_overlay_mode_pill_refresh(zvp_ui_t *ui, const zvp_runtime_t *rt)
{
    (void)ui;
    if (!rt || !s_mpill.pill_btn || !s_mpill.lbl_text) {
        return;
    }
    char txt[40];
    zvp_mode_pill_tone_t tone = ZVP_MODE_PILL_TONE_PHOTO;
    zvp_mode_preset_format_pill(&rt->mode_preset, zvp_monotonic_ms(), txt, sizeof(txt), &tone);
    zvp_ui_set_label_if_changed(s_mpill.lbl_text, txt);
    mpill_apply_tone(tone);
}

void zvp_ui_overlay_mode_pill_sync(zvp_ui_t *ui, bool show, int32_t y_pos,
                                      const zvp_runtime_t *rt)
{
    (void)ui;
    if (!s_mpill.pill_btn) {
        return;
    }
    if (show && s_mpill.last_y != y_pos) {
        s_mpill.last_y = y_pos;
        zvp_ui_set_pos_if_changed(s_mpill.pill_btn, ZVP_MODE_PILL_X, y_pos);
    }
    if (show) {
        if (rt) {
            zvp_ui_overlay_mode_pill_refresh(ui, rt);
        }
        if (!s_mpill.shown) {
            s_mpill.shown = true;
            lv_obj_clear_flag(s_mpill.pill_btn, LV_OBJ_FLAG_HIDDEN);
        }
    } else if (s_mpill.shown) {
        s_mpill.shown = false;
        lv_obj_add_flag(s_mpill.pill_btn, LV_OBJ_FLAG_HIDDEN);
    }
}

void zvp_ui_overlay_mode_pill_invalidate(void)
{
    s_mpill.last_tone = -1;
    if (s_mpill.pill_btn) {
        lv_obj_invalidate(s_mpill.pill_btn);
    }
}

#endif /* ZVP_FEAT_MODE_PRESET */
