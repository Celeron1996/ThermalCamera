#include "player_gui.h"
#include "playlist.h"
#include "player.h"

#include "lvgl.h"
#include "log.h"

#include <stdio.h>
#include <string.h>

#define GUI_W   272
#define GUI_H   480

/* ---------------- palette (dark music theme) ---------------- */
#define C_BG        lv_color_hex(0x0D0D16)   /* main background          */
#define C_BG_2      lv_color_hex(0x13131D)   /* header / footer band    */
#define C_CARD      lv_color_hex(0x1C1C2B)   /* card background         */
#define C_CARD_PR   lv_color_hex(0x2A2A3F)   /* card pressed            */
#define C_ACCENT    lv_color_hex(0x7C5CFF)   /* primary accent (violet) */
#define C_ACCENT_2  lv_color_hex(0x2BD2FF)   /* secondary accent (cyan) */
#define C_TEXT      lv_color_hex(0xF0F0F6)   /* primary text            */
#define C_SUB       lv_color_hex(0x8B8BA0)   /* secondary text          */
#define C_TRACK     lv_color_hex(0x2B2B40)   /* slider track            */
#define C_WHITE     lv_color_hex(0xFFFFFF)

/* ---------------- widgets ---------------- */
static lv_obj_t *s_scr_list;
static lv_obj_t *s_scr_player;
static lv_obj_t *s_dir_label;
static lv_obj_t *s_list_container;

static lv_obj_t *s_p_title;
static lv_obj_t *s_p_time_cur;
static lv_obj_t *s_p_time_total;
static lv_obj_t *s_p_progress;
static lv_obj_t *s_p_play_btn;
static lv_obj_t *s_p_play_icon;
static lv_obj_t *s_vol_icon_btn;
static lv_obj_t *s_p_vol_slider;
static lv_obj_t *s_p_vol_label;
static lv_timer_t *s_timer;
static lv_timer_t *s_vol_timer;
static volatile uint8_t s_ui_dragging = 0;
static uint8_t s_vol_visible = 0;

static void refresh_list(void);

/* ---------------- helpers ---------------- */

static void style_screen(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, C_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
}

static void style_round_btn(lv_obj_t *btn, lv_color_t bg, uint32_t radius)
{
    lv_obj_set_style_bg_color(btn, bg, LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_STATE_DEFAULT);
    lv_obj_set_style_radius(btn, radius, LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(btn, 0, LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_color(btn, lv_color_hex(0x000000), LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(btn, 8, LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_offset_y(btn, 3, LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_opa(btn, LV_OPA_40, LV_STATE_DEFAULT);
}

/* 从路径提取文件名（去掉目录与扩展名） */
static void file_name(const char *path, char *name, size_t name_sz)
{
    const char *slash = strrchr(path, '/');
    const char *dot = strrchr(path, '.');
    const char *base = (slash != NULL) ? (slash + 1) : path;

    if (dot == NULL || dot <= base)
    {
        snprintf(name, name_sz, "%s", base);
        return;
    }

    size_t nlen = (size_t)(dot - base);
    if (nlen >= name_sz)
    {
        nlen = name_sz - 1;
    }
    memcpy(name, base, nlen);
    name[nlen] = '\0';
}

/* ---------------- file list page ---------------- */

static void list_item_click_cb(lv_event_t *e)
{
    uintptr_t idx = (uintptr_t)lv_event_get_user_data(e);
    playlist_item_t it;

    if (playlist_get((int)idx, &it) != 0)
    {
        return;
    }
    if (it.is_dir)
    {
        playlist_enter((int)idx);
        refresh_list();
    }
    else if (it.is_audio)
    {
        player_play_index((int)idx);
        lv_screen_load(s_scr_player);
    }
}

static void refresh_list(void)
{
    int i, cnt;
    char cwd[PLAY_PATH_MAX];

    playlist_scan();
    playlist_cwd(cwd, sizeof(cwd));
    lv_label_set_text(s_dir_label, cwd);
    lv_obj_clean(s_list_container);

    cnt = playlist_count();
    for (i = 0; i < cnt; i++)
    {
        playlist_item_t it;
        lv_obj_t *btn;
        lv_obj_t *icon;
        lv_obj_t *lbl;
        lv_color_t icon_color;

        if (playlist_get(i, &it) != 0)
        {
            continue;
        }

        btn = lv_button_create(s_list_container);
        lv_obj_set_size(btn, LV_PCT(100), 54);
        lv_obj_set_style_bg_color(btn, C_CARD, LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_STATE_DEFAULT);
        lv_obj_set_style_bg_color(btn, C_CARD_PR, LV_STATE_PRESSED);
        lv_obj_set_style_radius(btn, 14, LV_STATE_DEFAULT);
        lv_obj_set_style_border_width(btn, 0, LV_STATE_DEFAULT);
        lv_obj_set_style_pad_left(btn, 14, 0);
        lv_obj_set_style_pad_right(btn, 14, 0);
        lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(btn, 12, 0);
        lv_obj_add_event_cb(btn, list_item_click_cb, LV_EVENT_CLICKED,
                            (void *)(uintptr_t)i);

        icon = lv_label_create(btn);
        if (it.is_dir)
        {
            lv_label_set_text(icon, LV_SYMBOL_DIRECTORY);
            icon_color = C_ACCENT_2;
        }
        else if (it.is_audio)
        {
            lv_label_set_text(icon, LV_SYMBOL_AUDIO);
            icon_color = C_ACCENT;
        }
        else
        {
            lv_label_set_text(icon, LV_SYMBOL_FILE);
            icon_color = C_SUB;
        }
        lv_obj_set_style_text_font(icon, &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_color(icon, icon_color, 0);

        lbl = lv_label_create(btn);
        lv_label_set_text(lbl, it.name);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_flex_grow(lbl, 1);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(lbl, C_TEXT, 0);
    }
}

static void btn_up_click(lv_event_t *e)
{
    (void)e;
    playlist_up();
    refresh_list();
}

static void btn_refresh_click(lv_event_t *e)
{
    (void)e;
    refresh_list();
}

static void btn_to_player_click(lv_event_t *e)
{
    (void)e;
    lv_screen_load(s_scr_player);
}

static void create_list_page(void)
{
    lv_obj_t *header;
    lv_obj_t *btn;
    lv_obj_t *lbl;

    s_scr_list = lv_obj_create(NULL);
    lv_obj_set_size(s_scr_list, GUI_W, GUI_H);
    style_screen(s_scr_list);

    /* header */
    header = lv_obj_create(s_scr_list);
    lv_obj_set_size(header, LV_PCT(100), 58);
    lv_obj_set_style_bg_color(header, C_BG_2, 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_pad_left(header, 12, 0);
    lv_obj_set_style_pad_right(header, 12, 0);
    lv_obj_set_style_pad_top(header, 6, 0);
    lv_obj_set_style_pad_bottom(header, 6, 0);
    lv_obj_remove_flag(header, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(header, 8, 0);

    s_dir_label = lv_label_create(header);
    lv_label_set_text(s_dir_label, "/");
    lv_label_set_long_mode(s_dir_label, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(s_dir_label, 1);
    lv_obj_set_style_text_font(s_dir_label, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_dir_label, C_TEXT, 0);

    btn = lv_button_create(header);
    lv_obj_set_size(btn, 40, 40);
    style_round_btn(btn, C_CARD, 20);
    lv_obj_set_style_bg_color(btn, C_CARD_PR, LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, btn_up_click, LV_EVENT_CLICKED, NULL);
    lbl = lv_label_create(btn);
    lv_label_set_text(lbl, LV_SYMBOL_UP);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl, C_TEXT, 0);
    lv_obj_center(lbl);

    btn = lv_button_create(header);
    lv_obj_set_size(btn, 40, 40);
    style_round_btn(btn, C_CARD, 20);
    lv_obj_set_style_bg_color(btn, C_CARD_PR, LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, btn_refresh_click, LV_EVENT_CLICKED, NULL);
    lbl = lv_label_create(btn);
    lv_label_set_text(lbl, LV_SYMBOL_REFRESH);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl, C_TEXT, 0);
    lv_obj_center(lbl);

    btn = lv_button_create(header);
    lv_obj_set_size(btn, 40, 40);
    style_round_btn(btn, C_CARD, 20);
    lv_obj_set_style_bg_color(btn, C_CARD_PR, LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, btn_to_player_click, LV_EVENT_CLICKED, NULL);
    lbl = lv_label_create(btn);
    lv_label_set_text(lbl, LV_SYMBOL_LIST);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl, C_TEXT, 0);
    lv_obj_center(lbl);

    /* list container */
    s_list_container = lv_obj_create(s_scr_list);
    lv_obj_set_size(s_list_container, LV_PCT(100), LV_PCT(100));
    lv_obj_align(s_list_container, LV_ALIGN_TOP_LEFT, 0, 58);
    lv_obj_set_style_bg_opa(s_list_container, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_list_container, 0, 0);
    lv_obj_set_style_pad_all(s_list_container, 12, 0);
    lv_obj_set_flex_flow(s_list_container, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_list_container, LV_DIR_VER);
    lv_obj_set_style_pad_row(s_list_container, 8, 0);
}

/* ---------------- player page ---------------- */

static void btn_prev_click(lv_event_t *e)
{
    (void)e;
    player_prev();
}

static void btn_play_click(lv_event_t *e)
{
    (void)e;
    player_toggle();
}

static void btn_next_click(lv_event_t *e)
{
    (void)e;
    player_next();
}

static void btn_stop_click(lv_event_t *e)
{
    (void)e;
    player_stop();
}

static void btn_back_click(lv_event_t *e)
{
    (void)e;
    lv_screen_load(s_scr_list);
}

static void progress_slider_cb(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target(e);
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_PRESSED)
    {
        s_ui_dragging = 1;
    }
    else if (code == LV_EVENT_RELEASED)
    {
        player_status_t st;
        int32_t v = lv_slider_get_value(sl);

        s_ui_dragging = 0;
        if (player_get_status(&st) == 0 && st.duration_ms > 0)
        {
            uint32_t ms = (uint32_t)((uint64_t)v * st.duration_ms / 1000UL);
            player_seek_ms(ms);
        }
    }
}

static void hide_volume_bar(void)
{
    lv_obj_add_flag(s_p_vol_slider, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_p_vol_label, LV_OBJ_FLAG_HIDDEN);
    s_vol_visible = 0;
    if (s_vol_timer != NULL)
    {
        lv_timer_delete(s_vol_timer);
        s_vol_timer = NULL;
    }
}

static void vol_timer_cb(lv_timer_t *t)
{
    (void)t;
    s_vol_timer = NULL;   /* repeat_count=1，回调后由 LVGL 自动删除 */
    hide_volume_bar();
}

static void arm_vol_timer(void)
{
    if (s_vol_timer != NULL)
    {
        lv_timer_delete(s_vol_timer);
    }
    s_vol_timer = lv_timer_create(vol_timer_cb, 3000, NULL);
    if (s_vol_timer != NULL)
    {
        lv_timer_set_repeat_count(s_vol_timer, 1);
    }
}

static void show_volume_bar(void)
{
    lv_obj_clear_flag(s_p_vol_slider, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(s_p_vol_label, LV_OBJ_FLAG_HIDDEN);
    s_vol_visible = 1;
    arm_vol_timer();
}

static void vol_icon_click_cb(lv_event_t *e)
{
    (void)e;
    if (s_vol_visible)
    {
        hide_volume_bar();
    }
    else
    {
        show_volume_bar();
    }
}

static void vol_slider_cb(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target(e);
    int32_t v = lv_slider_get_value(sl);

    if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED)
    {
        char buf[16];

        player_set_volume((uint8_t)v);
        snprintf(buf, sizeof(buf), "%ld", (long)v);
        lv_label_set_text(s_p_vol_label, buf);
        arm_vol_timer();   /* 无操作 3 秒后自动隐藏 */
    }
}

static void style_slider(lv_obj_t *sl, lv_color_t track, lv_color_t ind)
{
    lv_obj_set_style_bg_color(sl, track, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(sl, LV_RADIUS_CIRCLE, LV_PART_MAIN);

    lv_obj_set_style_bg_color(sl, ind, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(sl, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);

    lv_obj_set_style_bg_color(sl, C_WHITE, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(sl, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(sl, 6, LV_PART_KNOB);
    lv_obj_set_style_shadow_color(sl, lv_color_hex(0x000000), LV_PART_KNOB);
    lv_obj_set_style_shadow_width(sl, 6, LV_PART_KNOB);
    lv_obj_set_style_shadow_offset_y(sl, 2, LV_PART_KNOB);
    lv_obj_set_style_shadow_opa(sl, LV_OPA_50, LV_PART_KNOB);
}

static void create_player_page(void)
{
    lv_obj_t *header;
    lv_obj_t *btn;
    lv_obj_t *lbl;
    lv_obj_t *album;
    lv_obj_t *row;

    s_scr_player = lv_obj_create(NULL);
    lv_obj_set_size(s_scr_player, GUI_W, GUI_H);
    style_screen(s_scr_player);

    /* header */
    header = lv_obj_create(s_scr_player);
    lv_obj_set_size(header, LV_PCT(100), 52);
    lv_obj_set_style_bg_color(header, C_BG_2, 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_pad_left(header, 12, 0);
    lv_obj_set_style_pad_right(header, 12, 0);
    lv_obj_remove_flag(header, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    btn = lv_button_create(header);
    lv_obj_set_size(btn, 40, 40);
    style_round_btn(btn, C_CARD, 20);
    lv_obj_set_style_bg_color(btn, C_CARD_PR, LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, btn_back_click, LV_EVENT_CLICKED, NULL);
    lbl = lv_label_create(btn);
    lv_label_set_text(lbl, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(lbl, C_TEXT, 0);
    lv_obj_center(lbl);

    lbl = lv_label_create(header);
    lv_label_set_text(lbl, "NOW PLAYING");
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lbl, C_SUB, 0);

    btn = lv_button_create(header);
    lv_obj_set_size(btn, 40, 40);
    style_round_btn(btn, C_CARD, 20);
    lv_obj_set_style_bg_color(btn, C_CARD_PR, LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, btn_stop_click, LV_EVENT_CLICKED, NULL);
    lbl = lv_label_create(btn);
    lv_label_set_text(lbl, LV_SYMBOL_STOP);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl, C_TEXT, 0);
    lv_obj_center(lbl);

    /* album art */
    album = lv_obj_create(s_scr_player);
    lv_obj_set_size(album, 190, 190);
    lv_obj_align(album, LV_ALIGN_TOP_MID, 0, 66);
    lv_obj_set_style_bg_color(album, C_ACCENT, 0);
    lv_obj_set_style_bg_grad_color(album, C_ACCENT_2, 0);
    lv_obj_set_style_bg_grad_dir(album, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(album, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(album, 30, 0);
    lv_obj_set_style_border_width(album, 0, 0);
    lv_obj_set_style_shadow_color(album, C_ACCENT, 0);
    lv_obj_set_style_shadow_width(album, 30, 0);
    lv_obj_set_style_shadow_offset_y(album, 12, 0);
    lv_obj_set_style_shadow_opa(album, LV_OPA_50, 0);
    lv_obj_remove_flag(album, LV_OBJ_FLAG_SCROLLABLE);

    lbl = lv_label_create(album);
    lv_label_set_text(lbl, LV_SYMBOL_AUDIO);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(lbl, C_WHITE, 0);
    lv_obj_center(lbl);

    /* title */
    s_p_title = lv_label_create(s_scr_player);
    lv_obj_set_width(s_p_title, GUI_W - 40);
    lv_label_set_long_mode(s_p_title, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_align(s_p_title, LV_ALIGN_TOP_MID, 0, 284);
    lv_obj_set_style_text_align(s_p_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_p_title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_p_title, C_TEXT, 0);

    /* progress */
    s_p_progress = lv_slider_create(s_scr_player);
    lv_obj_set_size(s_p_progress, GUI_W - 40, 20);
    lv_obj_align(s_p_progress, LV_ALIGN_TOP_MID, 0, 322);
    lv_slider_set_range(s_p_progress, 0, 1000);
    lv_slider_set_value(s_p_progress, 0, LV_ANIM_OFF);
    style_slider(s_p_progress, C_TRACK, C_ACCENT);
    lv_obj_add_event_cb(s_p_progress, progress_slider_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_p_progress, progress_slider_cb, LV_EVENT_RELEASED, NULL);

    /* time labels */
    s_p_time_cur = lv_label_create(s_scr_player);
    lv_label_set_text(s_p_time_cur, "00:00");
    lv_obj_align(s_p_time_cur, LV_ALIGN_TOP_LEFT, 20, 344);
    lv_obj_set_style_text_font(s_p_time_cur, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(s_p_time_cur, C_SUB, 0);

    s_p_time_total = lv_label_create(s_scr_player);
    lv_label_set_text(s_p_time_total, "00:00");
    lv_obj_align(s_p_time_total, LV_ALIGN_TOP_RIGHT, -20, 344);
    lv_obj_set_style_text_font(s_p_time_total, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(s_p_time_total, C_SUB, 0);

    /* controls */
    row = lv_obj_create(s_scr_player);
    lv_obj_set_size(row, LV_PCT(100), 72);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 360);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 24, 0);

    /* prev */
    btn = lv_button_create(row);
    lv_obj_set_size(btn, 52, 52);
    style_round_btn(btn, C_CARD, 26);
    lv_obj_set_style_bg_color(btn, C_CARD_PR, LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, btn_prev_click, LV_EVENT_CLICKED, NULL);
    lbl = lv_label_create(btn);
    lv_label_set_text(lbl, LV_SYMBOL_PREV);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(lbl, C_TEXT, 0);
    lv_obj_center(lbl);

    /* play / pause */
    s_p_play_btn = lv_button_create(row);
    lv_obj_set_size(s_p_play_btn, 72, 72);
    style_round_btn(s_p_play_btn, C_ACCENT, 36);
    lv_obj_set_style_bg_grad_color(s_p_play_btn, C_ACCENT_2, LV_STATE_DEFAULT);
    lv_obj_set_style_bg_grad_dir(s_p_play_btn, LV_GRAD_DIR_VER, LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_color(s_p_play_btn, C_ACCENT, LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_width(s_p_play_btn, 20, LV_STATE_DEFAULT);
    lv_obj_set_style_shadow_opa(s_p_play_btn, LV_OPA_50, LV_STATE_DEFAULT);
    lv_obj_add_event_cb(s_p_play_btn, btn_play_click, LV_EVENT_CLICKED, NULL);
    s_p_play_icon = lv_label_create(s_p_play_btn);
    lv_label_set_text(s_p_play_icon, LV_SYMBOL_PLAY);
    lv_obj_set_style_text_font(s_p_play_icon, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(s_p_play_icon, C_WHITE, 0);
    lv_obj_center(s_p_play_icon);

    /* next */
    btn = lv_button_create(row);
    lv_obj_set_size(btn, 52, 52);
    style_round_btn(btn, C_CARD, 26);
    lv_obj_set_style_bg_color(btn, C_CARD_PR, LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, btn_next_click, LV_EVENT_CLICKED, NULL);
    lbl = lv_label_create(btn);
    lv_label_set_text(lbl, LV_SYMBOL_NEXT);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(lbl, C_TEXT, 0);
    lv_obj_center(lbl);

    /* volume: 图标按钮 + 可展开进度条（默认隐藏，3 秒无操作自动隐藏） */
    row = lv_obj_create(s_scr_player);
    lv_obj_set_size(row, LV_PCT(100), 40);
    lv_obj_align(row, LV_ALIGN_BOTTOM_MID, 0, -8);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_set_style_pad_right(row, 12, 0);

    s_p_vol_slider = lv_slider_create(row);
    lv_obj_set_width(s_p_vol_slider, 140);
    lv_obj_set_height(s_p_vol_slider, 20);
    lv_slider_set_range(s_p_vol_slider, 0, 100);
    lv_slider_set_value(s_p_vol_slider, 63, LV_ANIM_OFF);
    style_slider(s_p_vol_slider, C_TRACK, C_ACCENT_2);
    lv_obj_add_event_cb(s_p_vol_slider, vol_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_flag(s_p_vol_slider, LV_OBJ_FLAG_HIDDEN);

    s_p_vol_label = lv_label_create(row);
    lv_label_set_text(s_p_vol_label, "63");
    lv_obj_set_width(s_p_vol_label, 30);
    lv_obj_set_style_text_align(s_p_vol_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_p_vol_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_p_vol_label, C_SUB, 0);
    lv_obj_add_flag(s_p_vol_label, LV_OBJ_FLAG_HIDDEN);

    s_vol_icon_btn = lv_button_create(row);
    lv_obj_set_size(s_vol_icon_btn, 40, 40);
    style_round_btn(s_vol_icon_btn, C_CARD, 20);
    lv_obj_set_style_bg_color(s_vol_icon_btn, C_CARD_PR, LV_STATE_PRESSED);
    lv_obj_add_event_cb(s_vol_icon_btn, vol_icon_click_cb, LV_EVENT_CLICKED, NULL);
    lbl = lv_label_create(s_vol_icon_btn);
    lv_label_set_text(lbl, LV_SYMBOL_VOLUME_MAX);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl, C_TEXT, 0);
    lv_obj_center(lbl);
}

/* ---------------- status refresh ---------------- */

static void refresh_cb(lv_timer_t *t)
{
    player_status_t st;
    char buf[96];

    (void)t;
    if (player_get_status(&st) != 0)
    {
        return;
    }

    {
        char name[96];

        file_name(st.title, name, sizeof(name));
        lv_label_set_text(s_p_title, name);
    }

    if (st.state == PLAYER_STATE_PLAYING)
    {
        lv_label_set_text(s_p_play_icon, LV_SYMBOL_PAUSE);
    }
    else
    {
        lv_label_set_text(s_p_play_icon, LV_SYMBOL_PLAY);
    }

    if (!s_ui_dragging && st.duration_ms > 0)
    {
        lv_slider_set_value(s_p_progress,
                            (int32_t)(((uint64_t)st.pos_ms * 1000UL) / st.duration_ms),
                            LV_ANIM_OFF);
    }

    {
        uint32_t pm = st.pos_ms / 60000UL;
        uint32_t ps = (st.pos_ms / 1000UL) % 60UL;
        uint32_t dm = st.duration_ms / 60000UL;
        uint32_t ds = (st.duration_ms / 1000UL) % 60UL;

        snprintf(buf, sizeof(buf), "%02lu:%02lu", (unsigned long)pm, (unsigned long)ps);
        lv_label_set_text(s_p_time_cur, buf);
        snprintf(buf, sizeof(buf), "%02lu:%02lu", (unsigned long)dm, (unsigned long)ds);
        lv_label_set_text(s_p_time_total, buf);
    }
}

/* ---------------- entry ---------------- */

void player_gui_init(void)
{
    LOG("gui: begin\r\n");
    lv_lock();
    playlist_init();
    LOG("gui: list init ok\r\n");
    create_list_page();
    LOG("gui: list page ok\r\n");
    create_player_page();
    LOG("gui: player page ok\r\n");
    refresh_list();
    LOG("gui: list refresh ok\r\n");
    lv_screen_load(s_scr_list);
    LOG("gui: screen load ok\r\n");
    s_timer = lv_timer_create(refresh_cb, 500, NULL);
    lv_unlock();
    if (s_timer == NULL)
    {
        LOG("player_gui: timer create failed\r\n");
    }
    LOG("gui: done\r\n");
}
