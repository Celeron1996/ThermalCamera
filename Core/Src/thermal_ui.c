/**
  * @file  thermal_ui.c
  * @brief LVGL user interface for the thermal camera.
  */

#include "thermal_ui.h"

#include "lvgl.h"
#include "thermal_types.h"
#include "thermal_processing.h"
#include "thermal_app.h"
#include "thermal_bmp.h"
#include "log.h"
#include "main.h"

#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"

/* Rendering refreshes at this period (ms). The picture is only redrawn when a
   new sensor frame arrives, so this is just the responsiveness of the UI. */
#define UI_REFRESH_MS   40U

#define UI_FONT         (&lv_font_montserrat_16)
#define UI_COLOR_BG     lv_color_hex(0x000000)
#define UI_COLOR_TEXT   lv_color_hex(0xE0E0E0)
#define UI_COLOR_ACCENT lv_color_hex(0x007ACC)

typedef struct {
    lv_obj_t *screen_live;
    lv_obj_t *screen_settings;

    lv_obj_t *canvas;               /* thermal image */
    lv_obj_t *img_container;
    lv_obj_t *overlay_label;
    lv_obj_t *status_label;

    lv_obj_t *dd_window;
    lv_obj_t *dd_refresh;
    lv_obj_t *sw_range;
    lv_obj_t *sw_overlay;
    lv_obj_t *sl_min;
    lv_obj_t *sl_max;
    lv_obj_t *sl_emiss;
    lv_obj_t *lbl_min;
    lv_obj_t *lbl_max;
    lv_obj_t *lbl_emiss;
    lv_obj_t *lbl_range_mode;

    uint8_t *rbuf;                  /* render buffer (max screen size)   */
    int      rbuf_cap;              /* bytes allocated                   */
    int      img_w;                 /* current image width               */
    int      img_h;                 /* current image height              */

    thermal_frame_t last_frame;
    bool            image_ok;
} thermal_ui_t;

static thermal_ui_t s_ui;

/* LVGL v9 switches use object states rather than set_checked(). */
static bool ui_switch_checked(lv_obj_t *obj)
{
    return lv_obj_has_state(obj, LV_STATE_CHECKED);
}

static void ui_switch_set_checked(lv_obj_t *obj, bool checked)
{
    if (checked) {
        lv_obj_add_state(obj, LV_STATE_CHECKED);
    } else {
        lv_obj_remove_state(obj, LV_STATE_CHECKED);
    }
}

/* The render buffer lives in SDRAM and is read by DMA2D when the canvas is
   blitted to the display; flush the written pixels out of the D-Cache first. */
static void ui_flush_render_cache(void)
{
    if (s_ui.rbuf != NULL && s_ui.img_w > 0 && s_ui.img_h > 0) {
        SCB_CleanDCache_by_Addr((uint32_t *)s_ui.rbuf,
                                (int32_t)((uint32_t)s_ui.img_w * (uint32_t)s_ui.img_h * 2U));
    }
}

/* -------------------------------------------------------------------------
 * Helpers
 * ----------------------------------------------------------------------- */

static void ui_style_screen(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
}

static void ui_style_text(lv_obj_t *obj)
{
    lv_obj_set_style_text_color(obj, UI_COLOR_TEXT, 0);
    lv_obj_set_style_text_font(obj, UI_FONT, 0);
}

static lv_obj_t *ui_make_label(lv_obj_t *parent, const char *text, lv_align_t align, int x, int y)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_label_set_text(lbl, text);
    lv_obj_align(lbl, align, x, y);
    ui_style_text(lbl);
    return lbl;
}

static lv_obj_t *ui_make_button(lv_obj_t *parent, const char *text,
                                lv_align_t align, int x, int y, int w, int h,
                                lv_event_cb_t cb)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, w, h);
    lv_obj_align(btn, align, x, y);
    lv_obj_set_style_bg_color(btn, UI_COLOR_ACCENT, 0);
    lv_obj_set_style_text_color(btn, UI_COLOR_TEXT, 0);
    lv_obj_set_style_text_font(btn, UI_FONT, 0);

    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, text);
    lv_obj_center(lbl);
    lv_obj_set_style_text_color(lbl, UI_COLOR_TEXT, 0);
    lv_obj_set_style_text_font(lbl, UI_FONT, 0);

    if (cb != NULL) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    }
    return btn;
}

/* Apply the current window setting to the canvas (size + position). */
static void ui_apply_window(void)
{
    lv_display_t *disp = lv_display_get_default();
    int sw = lv_display_get_horizontal_resolution(disp);
    int wh = lv_display_get_vertical_resolution(disp);
    int w, h;

    thermal_config_t cfg;
    thermal_app_config_get(&cfg);
    thermal_window_size(cfg.window, sw, wh, &w, &h);

    if (w == s_ui.img_w && h == s_ui.img_h) {
        return;
    }
    s_ui.img_w = w;
    s_ui.img_h = h;

    lv_canvas_set_buffer(s_ui.canvas, s_ui.rbuf, w, h, LV_COLOR_FORMAT_RGB565);
    lv_obj_align(s_ui.canvas, LV_ALIGN_CENTER, 0, 0);

    /* If we already have a picture, re-render with the new geometry. */
    if (s_ui.image_ok) {
        thermal_config_t c;
        thermal_app_config_get(&c);
        float rmin, rmax;
        if (c.range_mode == THERMAL_RANGE_AUTO) {
            rmin = s_ui.last_frame.tmin;
            rmax = s_ui.last_frame.tmax;
            if (rmax - rmin < 1.0f) { rmin -= 0.5f; rmax += 0.5f; }
        } else {
            rmin = c.range_min;
            rmax = c.range_max;
        }
        thermal_render_rgb565(s_ui.last_frame.temps, rmin, rmax, s_ui.rbuf, w, h);
        ui_flush_render_cache();
        lv_obj_invalidate(s_ui.canvas);
    }
}

/* -------------------------------------------------------------------------
 * Live view refresh (LVGL timer)
 * ----------------------------------------------------------------------- */

static void ui_center_temp(const thermal_frame_t *f, float *out)
{
    int cx = THERMAL_COLS / 2;
    int cy = THERMAL_ROWS / 2;
    *out = f->temps[cy * THERMAL_COLS + cx];
}

static void thermal_ui_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    thermal_config_t cfg;
    thermal_frame_t  frame;
    float rmin, rmax;

    /* Keep geometry in sync with the settings. */
    ui_apply_window();

    thermal_app_config_get(&cfg);

    if (thermal_app_frame_new(&frame)) {
        s_ui.last_frame = frame;

        if (frame.status != THERMAL_STATUS_OK) {
            char text[48];
            snprintf(text, sizeof(text), "SENSOR %s",
                     frame.status == THERMAL_STATUS_NO_SENSOR ? "NOT FOUND" :
                     (frame.status == THERMAL_STATUS_READ_ERROR ? "READ ERROR" : "NOT READY"));
            lv_label_set_text(s_ui.status_label, text);
            lv_obj_clear_flag(s_ui.status_label, LV_OBJ_FLAG_HIDDEN);
            return;
        }

        s_ui.image_ok = true;

        if (cfg.range_mode == THERMAL_RANGE_AUTO) {
            rmin = frame.tmin;
            rmax = frame.tmax;
            if (rmax - rmin < 1.0f) { rmin -= 0.5f; rmax += 0.5f; }
        } else {
            rmin = cfg.range_min;
            rmax = cfg.range_max;
        }

        thermal_render_rgb565(frame.temps, rmin, rmax, s_ui.rbuf, s_ui.img_w, s_ui.img_h);
        ui_flush_render_cache();

        if (cfg.show_overlay) {
            float tc;
            ui_center_temp(&frame, &tc);
            char line[48];
            snprintf(line, sizeof(line), "CENTER %.1f C   AMB %.1f C", tc, frame.ta);
            lv_label_set_text(s_ui.overlay_label, line);
            snprintf(line, sizeof(line), "MIN %.1f   MAX %.1f C", rmin, rmax);
            lv_label_set_text(s_ui.status_label, line);
            lv_obj_clear_flag(s_ui.overlay_label, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(s_ui.status_label, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_ui.overlay_label, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(s_ui.status_label, LV_OBJ_FLAG_HIDDEN);
        }

        lv_obj_invalidate(s_ui.canvas);
    }
}

/* -------------------------------------------------------------------------
 * Settings event handlers
 * ----------------------------------------------------------------------- */

static void config_update(void)
{
    thermal_config_t cfg;
    thermal_app_config_get(&cfg);

    cfg.window       = (thermal_window_t)lv_dropdown_get_selected(s_ui.dd_window);
    cfg.refresh_idx  = (uint8_t)lv_dropdown_get_selected(s_ui.dd_refresh);
    cfg.range_mode   = ui_switch_checked(s_ui.sw_range) ? THERMAL_RANGE_MANUAL : THERMAL_RANGE_AUTO;
    cfg.show_overlay = ui_switch_checked(s_ui.sw_overlay);
    cfg.range_min    = (float)lv_slider_get_value(s_ui.sl_min) / 10.0f;
    cfg.range_max    = (float)lv_slider_get_value(s_ui.sl_max) / 10.0f;
    cfg.emissivity   = (float)lv_slider_get_value(s_ui.sl_emiss) / 100.0f;   /* 0.50..1.00 */

    thermal_app_config_set(&cfg);
    ui_apply_window();
}

static void refresh_labels(void)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "MIN %.1f C", (float)lv_slider_get_value(s_ui.sl_min) / 10.0f);
    lv_label_set_text(s_ui.lbl_min, buf);
    snprintf(buf, sizeof(buf), "MAX %.1f C", (float)lv_slider_get_value(s_ui.sl_max) / 10.0f);
    lv_label_set_text(s_ui.lbl_max, buf);
    snprintf(buf, sizeof(buf), "EMISS %.2f", (float)lv_slider_get_value(s_ui.sl_emiss) / 100.0f);
    lv_label_set_text(s_ui.lbl_emiss, buf);
    lv_label_set_text(s_ui.lbl_range_mode,
                      ui_switch_checked(s_ui.sw_range) ? "Range: manual" : "Range: auto");
}

static void on_dd_window(lv_event_t *e) { (void)e; config_update(); }
static void on_dd_refresh(lv_event_t *e) { (void)e; config_update(); }
static void on_sw_range(lv_event_t *e) { (void)e; config_update(); refresh_labels(); }
static void on_sw_overlay(lv_event_t *e) { (void)e; config_update(); }
static void on_sl(lv_event_t *e)
{
    /* Sliders clamp min < max. */
    int32_t mn = lv_slider_get_value(s_ui.sl_min);
    int32_t mx = lv_slider_get_value(s_ui.sl_max);
    if (mn >= mx) {
        if ((lv_obj_t *)lv_event_get_target(e) == s_ui.sl_min) {
            lv_slider_set_value(s_ui.sl_min, mx - 1, LV_ANIM_OFF);
        } else {
            lv_slider_set_value(s_ui.sl_max, mn + 1, LV_ANIM_OFF);
        }
    }
    config_update();
    refresh_labels();
}
static void on_emiss(lv_event_t *e) { (void)e; config_update(); refresh_labels(); }

static void on_btn_settings(lv_event_t *e)
{
    (void)e;
    lv_screen_load(s_ui.screen_settings);
}

static void on_btn_back(lv_event_t *e)
{
    (void)e;
    lv_screen_load(s_ui.screen_live);
}

static void on_btn_save(lv_event_t *e)
{
    (void)e;
    if (!s_ui.image_ok) {
        lv_label_set_text(s_ui.status_label, "NO IMAGE TO SAVE");
        return;
    }
    char path[64];
    int ret = thermal_bmp_save_auto(s_ui.rbuf, s_ui.img_w, s_ui.img_h, path, sizeof(path));
    if (ret == 0) {
        char text[96];
        snprintf(text, sizeof(text), "SAVED %s", path);
        lv_label_set_text(s_ui.status_label, text);
    } else {
        lv_label_set_text(s_ui.status_label, "SAVE FAILED");
    }
    LOG("BMP save ret=%d\r\n", ret);
}

/* -------------------------------------------------------------------------
 * Page construction
 * ----------------------------------------------------------------------- */

static void build_live_screen(void)
{
    lv_display_t *disp = lv_display_get_default();
    int sw = lv_display_get_horizontal_resolution(disp);
    int sh = lv_display_get_vertical_resolution(disp);

    lv_obj_t *scr = lv_obj_create(NULL);
    ui_style_screen(scr);
    s_ui.screen_live = scr;

    /* Top title */
    ui_make_label(scr, "THERMAL CAMERA", LV_ALIGN_TOP_MID, 0, 6);

    /* Image container (canvas is centered inside). */
    lv_obj_t *cont = lv_obj_create(scr);
    lv_obj_set_size(cont, sw - 16, sh - 146);
    lv_obj_align(cont, LV_ALIGN_TOP_MID, 0, 28);
    lv_obj_set_style_bg_opa(cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cont, 1, 0);
    lv_obj_set_style_border_color(cont, lv_color_hex(0x333333), 0);
    lv_obj_set_style_pad_all(cont, 0, 0);
    lv_obj_set_scrollbar_mode(cont, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);
    s_ui.img_container = cont;

    s_ui.canvas = lv_canvas_create(cont);
    lv_obj_align(s_ui.canvas, LV_ALIGN_CENTER, 0, 0);

    s_ui.overlay_label = ui_make_label(scr, "", LV_ALIGN_TOP_LEFT, 12, sh - 108);
    s_ui.status_label  = ui_make_label(scr, "", LV_ALIGN_TOP_LEFT, 12, sh - 88);

    /* Bottom buttons */
    ui_make_button(scr, "SETTINGS", LV_ALIGN_BOTTOM_LEFT, 12, -12, 100, 44, on_btn_settings);
    ui_make_button(scr, "SAVE", LV_ALIGN_BOTTOM_RIGHT, -12, -12, 100, 44, on_btn_save);

    lv_obj_add_flag(s_ui.overlay_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_ui.status_label, LV_OBJ_FLAG_HIDDEN);
}

static void build_settings_screen(void)
{
    lv_display_t *disp = lv_display_get_default();
    int sh = lv_display_get_vertical_resolution(disp);

    lv_obj_t *scr = lv_obj_create(NULL);
    ui_style_screen(scr);
    s_ui.screen_settings = scr;

    ui_make_label(scr, "SETTINGS", LV_ALIGN_TOP_MID, 0, 6);

    int y = 48;

    /* Window size */
    ui_make_label(scr, "Window", LV_ALIGN_TOP_LEFT, 12, y);
    s_ui.dd_window = lv_dropdown_create(scr);
    lv_dropdown_set_options(s_ui.dd_window, "Original\nHalf\nFull");
    lv_dropdown_set_selected(s_ui.dd_window, 2);
    lv_obj_set_size(s_ui.dd_window, 110, 34);
    lv_obj_align(s_ui.dd_window, LV_ALIGN_TOP_RIGHT, -12, y - 2);
    lv_obj_add_event_cb(s_ui.dd_window, on_dd_window, LV_EVENT_VALUE_CHANGED, NULL);
    y += 46;

    /* Refresh rate */
    ui_make_label(scr, "Refresh", LV_ALIGN_TOP_LEFT, 12, y);
    s_ui.dd_refresh = lv_dropdown_create(scr);
    lv_dropdown_set_options(s_ui.dd_refresh,
                            "0.5 Hz\n1 Hz\n2 Hz\n4 Hz\n8 Hz\n16 Hz\n32 Hz");
    lv_dropdown_set_selected(s_ui.dd_refresh, 4);
    lv_obj_set_size(s_ui.dd_refresh, 110, 34);
    lv_obj_align(s_ui.dd_refresh, LV_ALIGN_TOP_RIGHT, -12, y - 2);
    lv_obj_add_event_cb(s_ui.dd_refresh, on_dd_refresh, LV_EVENT_VALUE_CHANGED, NULL);
    y += 46;

    /* Range mode */
    s_ui.lbl_range_mode = ui_make_label(scr, "Range: auto", LV_ALIGN_TOP_LEFT, 12, y);
    s_ui.sw_range = lv_switch_create(scr);
    lv_obj_align(s_ui.sw_range, LV_ALIGN_TOP_RIGHT, -12, y);
    lv_obj_add_event_cb(s_ui.sw_range, on_sw_range, LV_EVENT_VALUE_CHANGED, NULL);
    y += 46;

    /* Min */
    ui_make_label(scr, "Min", LV_ALIGN_TOP_LEFT, 12, y);
    s_ui.sl_min = lv_slider_create(scr);
    lv_slider_set_range(s_ui.sl_min, -200, 800);  /* -20.0 .. 80.0 C */
    lv_slider_set_value(s_ui.sl_min, 250, LV_ANIM_OFF);
    lv_obj_set_size(s_ui.sl_min, 130, 10);
    lv_obj_align(s_ui.sl_min, LV_ALIGN_TOP_RIGHT, -76, y + 4);
    s_ui.lbl_min = ui_make_label(scr, "MIN 25.0 C", LV_ALIGN_TOP_RIGHT, -12, y - 2);
    lv_obj_add_event_cb(s_ui.sl_min, on_sl, LV_EVENT_VALUE_CHANGED, NULL);
    y += 40;

    /* Max */
    ui_make_label(scr, "Max", LV_ALIGN_TOP_LEFT, 12, y);
    s_ui.sl_max = lv_slider_create(scr);
    lv_slider_set_range(s_ui.sl_max, -200, 800);
    lv_slider_set_value(s_ui.sl_max, 400, LV_ANIM_OFF);
    lv_obj_set_size(s_ui.sl_max, 130, 10);
    lv_obj_align(s_ui.sl_max, LV_ALIGN_TOP_RIGHT, -76, y + 4);
    s_ui.lbl_max = ui_make_label(scr, "MAX 40.0 C", LV_ALIGN_TOP_RIGHT, -12, y - 2);
    lv_obj_add_event_cb(s_ui.sl_max, on_sl, LV_EVENT_VALUE_CHANGED, NULL);
    y += 44;

    /* Emissivity */
    ui_make_label(scr, "Emissivity", LV_ALIGN_TOP_LEFT, 12, y);
    s_ui.sl_emiss = lv_slider_create(scr);
    lv_slider_set_range(s_ui.sl_emiss, 50, 100);
    lv_slider_set_value(s_ui.sl_emiss, 95, LV_ANIM_OFF);
    lv_obj_set_size(s_ui.sl_emiss, 110, 10);
    lv_obj_align(s_ui.sl_emiss, LV_ALIGN_TOP_RIGHT, -76, y + 4);
    s_ui.lbl_emiss = ui_make_label(scr, "EMISS 0.95", LV_ALIGN_TOP_RIGHT, -12, y - 2);
    lv_obj_add_event_cb(s_ui.sl_emiss, on_emiss, LV_EVENT_VALUE_CHANGED, NULL);
    y += 44;

    /* Overlay */
    ui_make_label(scr, "Overlay", LV_ALIGN_TOP_LEFT, 12, y);
    s_ui.sw_overlay = lv_switch_create(scr);
    ui_switch_set_checked(s_ui.sw_overlay, true);
    lv_obj_align(s_ui.sw_overlay, LV_ALIGN_TOP_RIGHT, -12, y);
    lv_obj_add_event_cb(s_ui.sw_overlay, on_sw_overlay, LV_EVENT_VALUE_CHANGED, NULL);
    y += 52;

    /* Back */
    (void)sh;
    ui_make_button(scr, "BACK", LV_ALIGN_BOTTOM_MID, 0, -12, 120, 44, on_btn_back);
}

/* -------------------------------------------------------------------------
 * Public
 * ----------------------------------------------------------------------- */

void thermal_ui_create(void)
{
    if (s_ui.rbuf != NULL) {
        return;   /* already created */
    }

    thermal_processing_init();

    lv_display_t *disp = lv_display_get_default();
    int sw = lv_display_get_horizontal_resolution(disp);
    int sh = lv_display_get_vertical_resolution(disp);

    /* Render buffer sized for the largest possible image (full screen). */
    s_ui.rbuf_cap = (int)((uint32_t)sw * (uint32_t)sh * 2U);
    s_ui.rbuf = pvPortMalloc((size_t)s_ui.rbuf_cap);
    if (s_ui.rbuf == NULL) {
        LOG("thermal_ui: render buffer alloc failed\r\n");
        return;
    }
    memset(s_ui.rbuf, 0, (size_t)s_ui.rbuf_cap);

    build_live_screen();
    build_settings_screen();

    lv_screen_load(s_ui.screen_live);

    lv_timer_create(thermal_ui_timer_cb, UI_REFRESH_MS, NULL);

    LOG("thermal_ui: created\r\n");
}

