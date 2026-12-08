/*
 * Simple touch calculator for LilyGO T-Display-S3-Long (LVGL 8.3.0)
 *
 * This file is UI only. Display, touch and LVGL setup (pins, flush, indev)
 * are done in sketch.ino, so nothing here guesses pins.
 *
 * Layout (landscape 640x180):
 *   - keypad on the LEFT
 *   - readout on the RIGHT, three lines:
 *        top    : the number being typed
 *        middle : the equation, e.g.  132 x 4
 *        bottom : the answer,   e.g.  = 528
 * Portrait (180x640) puts the readout on top and keys below.
 * Fonts: uses the largest Montserrat font enabled in lv_conf.h (14 minimum).
 */
#ifndef LVGL_CALCULATOR_H
#define LVGL_CALCULATOR_H

#include <lvgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if LV_FONT_MONTSERRAT_28
  #define CALC_FONT_MAIN (&lv_font_montserrat_28)
#elif LV_FONT_MONTSERRAT_24
  #define CALC_FONT_MAIN (&lv_font_montserrat_24)
#elif LV_FONT_MONTSERRAT_18
  #define CALC_FONT_MAIN (&lv_font_montserrat_18)
#else
  #define CALC_FONT_MAIN (&lv_font_montserrat_14)
#endif

#if LV_FONT_MONTSERRAT_18
  #define CALC_FONT_KEYS (&lv_font_montserrat_18)
#elif LV_FONT_MONTSERRAT_16
  #define CALC_FONT_KEYS (&lv_font_montserrat_16)
#else
  #define CALC_FONT_KEYS (&lv_font_montserrat_14)
#endif

#define CALC_MAX_DIGITS 10

static lv_obj_t *calc_entry_lbl;    // top    : number being typed
static lv_obj_t *calc_expr_lbl;     // middle : equation
static lv_obj_t *calc_result_lbl;   // bottom : = answer

static char   calc_entry[24] = "0";   // number being typed / shown
static char   calc_eq[64]    = "";    // equation text, e.g. "132 x" or "132 x 4"
static double calc_acc       = 0;     // stored left operand
static char   calc_op        = 0;     // pending operator: + - * /
static bool   calc_fresh     = true;  // next digit starts a new number
static bool   calc_error     = false;
static bool   calc_done      = false; // "=" was just pressed, answer is shown

static const char *calc_map[] = {
  "C", "<", "+/-", "/", "\n",
  "7", "8", "9",   "x", "\n",
  "4", "5", "6",   "-", "\n",
  "1", "2", "3",   "+", "\n",
  "0", ".", "=",   ""
};

static void calc_refresh() {
  char buf[96];

  // top: the number being typed
  if (calc_error)      lv_label_set_text(calc_entry_lbl, "Error");
  else if (calc_done)  lv_label_set_text(calc_entry_lbl, "");
  else                 lv_label_set_text(calc_entry_lbl, calc_entry);

  // middle: the equation
  if (calc_error) {
    buf[0] = '\0';
  } else if (calc_done) {
    snprintf(buf, sizeof(buf), "%s", calc_eq);
  } else if (calc_op) {
    if (calc_fresh) snprintf(buf, sizeof(buf), "%s", calc_eq);
    else            snprintf(buf, sizeof(buf), "%s %s", calc_eq, calc_entry);
  } else {
    buf[0] = '\0';
  }
  lv_label_set_text(calc_expr_lbl, buf);

  // bottom: the answer
  if (calc_done && !calc_error) {
    snprintf(buf, sizeof(buf), "= %s", calc_entry);
    lv_label_set_text(calc_result_lbl, buf);
  } else {
    lv_label_set_text(calc_result_lbl, "");
  }
}

static void calc_reset() {
  strcpy(calc_entry, "0");
  calc_eq[0] = '\0';
  calc_acc = 0;
  calc_op = 0;
  calc_fresh = true;
  calc_error = false;
  calc_done = false;
}

static void calc_set_number(double v) {
  snprintf(calc_entry, sizeof(calc_entry), "%.9g", v);
}

// Apply pending operator to calc_acc using the current entry.
static void calc_apply() {
  double b = atof(calc_entry);
  switch (calc_op) {
    case '+': calc_acc += b; break;
    case '-': calc_acc -= b; break;
    case '*': calc_acc *= b; break;
    case '/':
      if (b == 0) { calc_error = true; return; }
      calc_acc /= b;
      break;
    default:  calc_acc = b; break;
  }
  calc_set_number(calc_acc);
}

// Start a new calculation after an answer was shown (typing a digit or ".").
static void calc_start_new() {
  calc_eq[0] = '\0';
  calc_op = 0;
  calc_done = false;
  calc_fresh = true;
}

static void calc_press(const char *t) {
  if (calc_error && strcmp(t, "C") != 0) calc_reset();

  if (strlen(t) == 1 && t[0] >= '0' && t[0] <= '9') {
    if (calc_done) calc_start_new();
    if (calc_fresh) { calc_entry[0] = '\0'; calc_fresh = false; }
    if (strcmp(calc_entry, "0") == 0) calc_entry[0] = '\0';
    if (strlen(calc_entry) < CALC_MAX_DIGITS) strcat(calc_entry, t);
    if (calc_entry[0] == '\0') strcpy(calc_entry, "0");
  }
  else if (strcmp(t, ".") == 0) {
    if (calc_done) calc_start_new();
    if (calc_fresh) { strcpy(calc_entry, "0"); calc_fresh = false; }
    if (!strchr(calc_entry, '.') && strlen(calc_entry) < CALC_MAX_DIGITS) strcat(calc_entry, ".");
  }
  else if (strcmp(t, "C") == 0) {
    calc_reset();
  }
  else if (strcmp(t, "<") == 0) {
    if (!calc_fresh) {
      size_t n = strlen(calc_entry);
      if (n > 1) calc_entry[n - 1] = '\0'; else strcpy(calc_entry, "0");
      if (strcmp(calc_entry, "-") == 0) strcpy(calc_entry, "0");
    }
  }
  else if (strcmp(t, "+/-") == 0) {
    if (calc_done) calc_start_new();   // the answer becomes a new number
    if (strcmp(calc_entry, "0") != 0) {
      if (calc_entry[0] == '-') memmove(calc_entry, calc_entry + 1, strlen(calc_entry));
      else { memmove(calc_entry + 1, calc_entry, strlen(calc_entry) + 1); calc_entry[0] = '-'; }
    }
  }
  else if (strcmp(t, "=") == 0) {
    if (calc_op) {
      size_t n = strlen(calc_eq);
      snprintf(calc_eq + n, sizeof(calc_eq) - n, " %s", calc_entry);   // "132 x" -> "132 x 4"
      calc_apply();
      calc_op = 0;
      calc_fresh = true;
      calc_done = !calc_error;
    }
  }
  else {  // + - x /
    char op = (t[0] == 'x') ? '*' : t[0];
    char opc = t[0];                       // character shown in the equation
    if (calc_done) { calc_done = false; calc_op = 0; }   // keep going from the answer

    if (calc_op && calc_fresh) {
      // operator pressed twice: just replace it
      size_t n = strlen(calc_eq);
      if (n > 0) calc_eq[n - 1] = opc;
    } else {
      if (calc_op) calc_apply();           // chain: 2 + 3 + ...
      else calc_acc = atof(calc_entry);
      if (!calc_error) snprintf(calc_eq, sizeof(calc_eq), "%s %c", calc_entry, opc);
    }
    calc_op = op;
    calc_fresh = true;
  }
  calc_refresh();
}

static void calc_btn_cb(lv_event_t *e) {
  lv_obj_t *m = lv_event_get_target(e);
  uint32_t id = lv_btnmatrix_get_selected_btn(m);
  if (id == LV_BTNMATRIX_BTN_NONE) return;
  const char *t = lv_btnmatrix_get_btn_text(m, id);
  if (t) calc_press(t);
}

// Colour operator and "=" keys differently.
static void calc_draw_cb(lv_event_t *e) {
  lv_obj_draw_part_dsc_t *dsc = (lv_obj_draw_part_dsc_t *)lv_event_get_param(e);
  if (dsc->class_p != &lv_btnmatrix_class || dsc->type != LV_BTNMATRIX_DRAW_PART_BTN) return;
  const char *t = lv_btnmatrix_get_btn_text(lv_event_get_target(e), dsc->id);
  if (!t) return;
  if (strcmp(t, "=") == 0) {
    dsc->rect_dsc->bg_color = lv_palette_main(LV_PALETTE_ORANGE);
  } else if (strcmp(t, "/") == 0 || strcmp(t, "x") == 0 || strcmp(t, "-") == 0 || strcmp(t, "+") == 0) {
    dsc->rect_dsc->bg_color = lv_palette_darken(LV_PALETTE_ORANGE, 2);
  } else if (strcmp(t, "C") == 0 || strcmp(t, "<") == 0 || strcmp(t, "+/-") == 0) {
    dsc->rect_dsc->bg_color = lv_palette_darken(LV_PALETTE_GREY, 2);
  }
}

static void calculator_create() {
  lv_obj_t *scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
  lv_obj_set_style_pad_all(scr, 0, 0);

  lv_coord_t W = lv_disp_get_hor_res(NULL);
  lv_coord_t H = lv_disp_get_ver_res(NULL);
  bool land = W > H;

  // Readout panel
  lv_obj_t *panel = lv_obj_create(scr);
  lv_obj_set_style_bg_color(panel, lv_color_hex(0x101010), 0);
  lv_obj_set_style_border_width(panel, 0, 0);
  lv_obj_set_style_radius(panel, 0, 0);
  lv_obj_set_style_pad_all(panel, 6, 0);
  lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *keys = lv_btnmatrix_create(scr);

  if (land) {
    // keypad on the left, readout on the right
    lv_obj_set_size(keys, W * 65 / 100, H);
    lv_obj_align(keys, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_size(panel, W * 35 / 100, H);
    lv_obj_align(panel, LV_ALIGN_RIGHT_MID, 0, 0);
  } else {
    lv_coord_t ph = 140;
    lv_obj_set_size(panel, W, ph);
    lv_obj_align(panel, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_size(keys, W, H - ph);
    lv_obj_align(keys, LV_ALIGN_BOTTOM_MID, 0, 0);
  }

  // top: number being typed
  calc_entry_lbl = lv_label_create(panel);
  lv_obj_set_width(calc_entry_lbl, lv_pct(100));
  lv_label_set_long_mode(calc_entry_lbl, LV_LABEL_LONG_CLIP);
  lv_obj_set_style_text_align(calc_entry_lbl, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_style_text_color(calc_entry_lbl, lv_color_white(), 0);
  lv_obj_set_style_text_font(calc_entry_lbl, CALC_FONT_MAIN, 0);
  lv_obj_align(calc_entry_lbl, LV_ALIGN_TOP_RIGHT, 0, 0);

  // middle: equation
  calc_expr_lbl = lv_label_create(panel);
  lv_obj_set_width(calc_expr_lbl, lv_pct(100));
  lv_label_set_long_mode(calc_expr_lbl, LV_LABEL_LONG_CLIP);
  lv_obj_set_style_text_align(calc_expr_lbl, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_style_text_color(calc_expr_lbl, lv_palette_lighten(LV_PALETTE_GREY, 1), 0);
  lv_obj_set_style_text_font(calc_expr_lbl, CALC_FONT_KEYS, 0);
  lv_obj_align(calc_expr_lbl, LV_ALIGN_RIGHT_MID, 0, 0);

  // bottom: answer
  calc_result_lbl = lv_label_create(panel);
  lv_obj_set_width(calc_result_lbl, lv_pct(100));
  lv_label_set_long_mode(calc_result_lbl, LV_LABEL_LONG_CLIP);
  lv_obj_set_style_text_align(calc_result_lbl, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_style_text_color(calc_result_lbl, lv_palette_main(LV_PALETTE_ORANGE), 0);
  lv_obj_set_style_text_font(calc_result_lbl, CALC_FONT_MAIN, 0);
  lv_obj_align(calc_result_lbl, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

  // Keypad
  lv_btnmatrix_set_map(keys, calc_map);
  lv_btnmatrix_set_btn_width(keys, 16, 2);   // "0" is double width
  lv_obj_set_style_bg_color(keys, lv_color_black(), 0);
  lv_obj_set_style_border_width(keys, 0, 0);
  lv_obj_set_style_radius(keys, 0, 0);
  lv_obj_set_style_pad_all(keys, 3, 0);
  lv_obj_set_style_pad_gap(keys, 3, 0);
  lv_obj_set_style_bg_color(keys, lv_color_hex(0x303030), LV_PART_ITEMS);
  lv_obj_set_style_text_color(keys, lv_color_white(), LV_PART_ITEMS);
  lv_obj_set_style_text_font(keys, CALC_FONT_KEYS, LV_PART_ITEMS);
  lv_obj_set_style_radius(keys, 8, LV_PART_ITEMS);
  lv_obj_add_event_cb(keys, calc_btn_cb, LV_EVENT_VALUE_CHANGED, NULL);
  lv_obj_add_event_cb(keys, calc_draw_cb, LV_EVENT_DRAW_PART_BEGIN, NULL);

  calc_reset();
  calc_refresh();
}

#endif  // LVGL_CALCULATOR_H
