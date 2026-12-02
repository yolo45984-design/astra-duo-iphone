/* Astra Duo iPhone — géométrie des écrans et des commandes. GPL-3.0-or-later. */
#include "astra_layout.h"
#include "libretro.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define M        8.0f   /* marge générale */
#define GAP      6.0f   /* espace entre deux écrans */
#define DPAD     132.0f
#define DPAD_GC  108.0f
#define STICK    118.0f
#define CST_GC   84.0f
#define CST_3DS  56.0f
#define BTN      58.0f
#define DIAMOND  50.0f
#define FACE     (2.0f * DIAMOND + BTN)  /* 158 */
#define AB_W     140.0f
#define AB_H     100.0f
#define SH_W     84.0f
#define SH2_W    62.0f
#define SH_H     40.0f
#define Z_W      70.0f
#define Z_H      36.0f
#define SS_W     72.0f
#define SS_H     32.0f
#define MENU     40.0f
#define FOCUS_K  0.42f  /* petit écran = 42 % de la hauteur du grand */

typedef enum { ROW_SHOULDER, ROW_STICK, ROW_DPAD, ROW_FACE, ROW_AB, ROW_CSTICK, ROW_Z, ROW_SELECT, ROW_START } row_kind;

typedef struct
{
   row_kind kind;
   float w, h;
} row_def;

typedef struct
{
   row_def rows[8];
   int count;
} column_def;

static bool is(const char *a, const char *b) { return a && b && !strcmp(a, b); }

bool astra_rect_intersects(astra_rect a, astra_rect b, float t)
{
   return a.x + t < b.x + b.w && b.x + t < a.x + a.w && a.y + t < b.y + b.h && b.y + t < a.y + a.h;
}

bool astra_rect_contains(astra_rect r, float x, float y)
{
   return x >= r.x && y >= r.y && x <= r.x + r.w && y <= r.y + r.h;
}

static astra_rect rect(float x, float y, float w, float h)
{
   astra_rect r = { x, y, w, h };
   return r;
}

void astra_layout_sources(const char *system, astra_rect *top, astra_rect *bottom)
{
   if (is(system, "3ds"))
   {
      /* Disposition « default » d'Azahar : 400×480, écran bas centré. */
      if (top) *top = rect(0.0f, 0.0f, 1.0f, 0.5f);
      if (bottom) *bottom = rect(40.0f / 400.0f, 0.5f, 320.0f / 400.0f, 0.5f);
   }
   else if (is(system, "ds"))
   {
      /* melonDS « Top/Bottom » sans espace : 256×384. */
      if (top) *top = rect(0.0f, 0.0f, 1.0f, 0.5f);
      if (bottom) *bottom = rect(0.0f, 0.5f, 1.0f, 0.5f);
   }
   else
   {
      if (top) *top = rect(0.0f, 0.0f, 1.0f, 1.0f);
      if (bottom) *bottom = rect(0.0f, 0.0f, 0.0f, 0.0f);
   }
}

/* ---------- colonnes de commandes ---------- */

static void add_row(column_def *c, row_kind k, float w, float h)
{
   if (c->count < 8)
   {
      c->rows[c->count].kind = k;
      c->rows[c->count].w = w;
      c->rows[c->count].h = h;
      c->count++;
   }
}

static void build_columns(const char *sys, bool landscape, column_def *left, column_def *right, column_def *center)
{
   bool gb = is(sys, "gb") || is(sys, "gbc");
   bool gba = is(sys, "gba");
   bool ds = is(sys, "ds");
   bool n3ds = is(sys, "3ds");
   bool gc = is(sys, "gc");
   memset(left, 0, sizeof(*left));
   memset(right, 0, sizeof(*right));
   memset(center, 0, sizeof(*center));

   if (gba || ds)
   {
      add_row(left, ROW_SHOULDER, SH_W, SH_H);
      add_row(right, ROW_SHOULDER, SH_W, SH_H);
   }
   if (n3ds || gc)
   {
      add_row(left, ROW_SHOULDER, SH_W + 8 + SH2_W, SH_H);
      add_row(right, ROW_SHOULDER, SH_W + 8 + SH2_W, SH_H);
   }
   if (n3ds || gc)
      add_row(left, ROW_STICK, STICK, STICK);
   add_row(left, ROW_DPAD, gc ? DPAD_GC : DPAD, gc ? DPAD_GC : DPAD);

   if (gc)
      add_row(right, ROW_Z, Z_W, Z_H);
   if (n3ds)
      add_row(right, ROW_CSTICK, CST_3DS, CST_3DS);
   if (gb || gba)
      add_row(right, ROW_AB, AB_W, AB_H);
   else
      add_row(right, ROW_FACE, FACE, FACE);
   if (gc)
      add_row(right, ROW_CSTICK, CST_GC, CST_GC);

   /* Select / Start : au centre en portrait, en bas des colonnes en paysage. */
   if (landscape)
   {
      if (!gc)
         add_row(left, ROW_SELECT, SS_W, SS_H);
      add_row(right, ROW_START, SS_W, SS_H);
   }
   else
   {
      if (!gc)
         add_row(center, ROW_SELECT, SS_W, SS_H);
      add_row(center, ROW_START, SS_W, SS_H);
   }
}

static float column_height(const column_def *c, float gap)
{
   float h = 0;
   int i;
   for (i = 0; i < c->count; i++)
      h += c->rows[i].h + (i ? gap : 0);
   return h;
}

static float column_width(const column_def *c)
{
   float w = 0;
   int i;
   for (i = 0; i < c->count; i++)
      if (c->rows[i].w > w)
         w = c->rows[i].w;
   return w;
}

static void push(astra_layout *l, int id, int shape, const char *label, astra_rect r)
{
   astra_control *c;
   if (l->control_count >= ASTRA_MAX_CONTROLS)
      return;
   c = &l->controls[l->control_count++];
   c->id = id;
   c->shape = shape;
   snprintf(c->label, sizeof(c->label), "%s", label);
   c->rect = r;
}

/* Place une rangée centrée en cx, à partir de y, à l'échelle u. */
static void emit_row(astra_layout *l, const char *sys, bool is_left, row_def row, float cx, float y, float u)
{
   bool gc = is(sys, "gc"), n3ds = is(sys, "3ds");
   float w = row.w * u, h = row.h * u;
   switch (row.kind)
   {
      case ROW_SHOULDER:
         if (n3ds || gc)
         {
            float a = SH_W * u, b = SH2_W * u, s = 8 * u, x0 = cx - (a + s + b) / 2;
            if (is_left)
            {
               push(l, gc ? RETRO_DEVICE_ID_JOYPAD_L2 : RETRO_DEVICE_ID_JOYPAD_L, ASTRA_SHAPE_PILL, "L", rect(x0, y, a, h));
               push(l, gc ? RETRO_DEVICE_ID_JOYPAD_L3 : RETRO_DEVICE_ID_JOYPAD_L2, ASTRA_SHAPE_PILL, gc ? "L½" : "ZL", rect(x0 + a + s, y, b, h));
            }
            else
            {
               push(l, gc ? RETRO_DEVICE_ID_JOYPAD_R3 : RETRO_DEVICE_ID_JOYPAD_R2, ASTRA_SHAPE_PILL, gc ? "R½" : "ZR", rect(x0, y, b, h));
               push(l, gc ? RETRO_DEVICE_ID_JOYPAD_R2 : RETRO_DEVICE_ID_JOYPAD_R, ASTRA_SHAPE_PILL, "R", rect(x0 + b + s, y, a, h));
            }
         }
         else
            push(l, is_left ? RETRO_DEVICE_ID_JOYPAD_L : RETRO_DEVICE_ID_JOYPAD_R, ASTRA_SHAPE_PILL,
                  is_left ? "L" : "R", rect(cx - w / 2, y, w, h));
         break;
      case ROW_STICK:
         push(l, ASTRA_CONTROL_STICK, ASTRA_SHAPE_STICK, "", rect(cx - w / 2, y, w, h));
         break;
      case ROW_CSTICK:
         push(l, ASTRA_CONTROL_CSTICK, ASTRA_SHAPE_STICK, "C", rect(cx - w / 2, y, w, h));
         break;
      case ROW_DPAD:
         push(l, ASTRA_CONTROL_DPAD, ASTRA_SHAPE_DPAD, "", rect(cx - w / 2, y, w, h));
         break;
      case ROW_Z:
         push(l, RETRO_DEVICE_ID_JOYPAD_R, ASTRA_SHAPE_PILL, "Z", rect(cx - w / 2, y, w, h));
         break;
      case ROW_FACE:
      {
         float b = BTN * u, d = DIAMOND * u, my = y + h / 2;
         push(l, RETRO_DEVICE_ID_JOYPAD_X, ASTRA_SHAPE_ROUND, "X", rect(cx - b / 2, my - d - b / 2, b, b));
         push(l, RETRO_DEVICE_ID_JOYPAD_Y, ASTRA_SHAPE_ROUND, "Y", rect(cx - d - b / 2, my - b / 2, b, b));
         push(l, RETRO_DEVICE_ID_JOYPAD_A, ASTRA_SHAPE_ROUND, "A", rect(cx + d - b / 2, my - b / 2, b, b));
         push(l, RETRO_DEVICE_ID_JOYPAD_B, ASTRA_SHAPE_ROUND, "B", rect(cx - b / 2, my + d - b / 2, b, b));
         break;
      }
      case ROW_AB:
      {
         float b = (BTN + 6) * u, my = y + h / 2;
         push(l, RETRO_DEVICE_ID_JOYPAD_B, ASTRA_SHAPE_ROUND, "B", rect(cx - 38 * u - b / 2, my + 16 * u - b / 2, b, b));
         push(l, RETRO_DEVICE_ID_JOYPAD_A, ASTRA_SHAPE_ROUND, "A", rect(cx + 38 * u - b / 2, my - 16 * u - b / 2, b, b));
         break;
      }
      case ROW_SELECT:
         push(l, RETRO_DEVICE_ID_JOYPAD_SELECT, ASTRA_SHAPE_PILL, "SELECT", rect(cx - w / 2, y, w, h));
         break;
      case ROW_START:
         push(l, RETRO_DEVICE_ID_JOYPAD_START, ASTRA_SHAPE_PILL, "START", rect(cx - w / 2, y, w, h));
         break;
   }
}

/* Empile une colonne dans [top, bottom], épaules ancrées en haut, reste centré. */
static void emit_column(astra_layout *l, const char *sys, bool is_left, const column_def *c,
      float cx, float top, float bottom, float u, float gap)
{
   int i = 0;
   float y = top;
   if (c->count && c->rows[0].kind == ROW_SHOULDER)
   {
      emit_row(l, sys, is_left, c->rows[0], cx, y, u);
      y += c->rows[0].h * u + gap;
      i = 1;
   }
   {
      float rest = 0;
      int k;
      for (k = i; k < c->count; k++)
         rest += c->rows[k].h * u + (k > i ? gap : 0);
      if (bottom - y > rest)
         y += (bottom - y - rest) / 2;
   }
   for (; i < c->count; i++)
   {
      emit_row(l, sys, is_left, c->rows[i], cx, y, u);
      y += c->rows[i].h * u + gap;
   }
}

/* ---------- écrans ---------- */

typedef struct { float aw, ah, bw, bh; } dual_units; /* tailles relatives (hauteur commune = 1) */

static dual_units dual_shape(const char *sys)
{
   dual_units d;
   if (is(sys, "3ds")) { d.aw = 400.0f / 240.0f; d.bw = 320.0f / 240.0f; }
   else { d.aw = 256.0f / 192.0f; d.bw = 256.0f / 192.0f; }
   d.ah = d.bh = 1.0f;
   return d;
}

/* Écran unique au rapport a, le plus grand possible dans la zone. */
static astra_rect fit(astra_rect area, float a, bool top_align)
{
   float w = area.w, h = w / a;
   if (h > area.h) { h = area.h; w = h * a; }
   return rect(area.x + (area.w - w) / 2, top_align ? area.y : area.y + (area.h - h) / 2, w, h);
}

static void scale_rect(astra_rect *r, float s, bool keep_top)
{
   float nw = r->w * s, nh = r->h * s;
   r->x += (r->w - nw) / 2;
   if (!keep_top)
      r->y += (r->h - nh) / 2;
   r->w = nw;
   r->h = nh;
}

/* Deux écrans dans la zone : renvoie top (0) et bottom (1). */
static void place_dual(astra_layout *l, const char *sys, int mode, astra_rect area, bool landscape, bool top_align)
{
   dual_units d = dual_shape(sys);
   astra_rect *t = &l->screen[0], *b = &l->screen[1];
   float h;
   switch (mode)
   {
      case ASTRA_SCREENS_SIDE:
      {
         h = (area.w - GAP) / (d.aw + d.bw);
         if (h > area.h) h = area.h;
         {
            float total = h * (d.aw + d.bw) + GAP;
            float x = area.x + (area.w - total) / 2;
            float y = top_align ? area.y : area.y + (area.h - h) / 2;
            *t = rect(x, y, h * d.aw, h);
            *b = rect(x + h * d.aw + GAP, y, h * d.bw, h);
         }
         break;
      }
      case ASTRA_SCREENS_FOCUS:
      case ASTRA_SCREENS_FOCUS_TOUCH:
      {
         bool touch_big = mode == ASTRA_SCREENS_FOCUS_TOUCH;
         float big_a = touch_big ? d.bw : d.aw, small_a = touch_big ? d.aw : d.bw;
         astra_rect *big = touch_big ? b : t, *small = touch_big ? t : b;
         if (landscape)
         {
            h = (area.w - GAP) / (big_a + small_a * FOCUS_K);
            if (h > area.h) h = area.h;
            {
               float hs = h * FOCUS_K;
               float total = h * big_a + GAP + hs * small_a;
               float x = area.x + (area.w - total) / 2;
               float y = area.y + (area.h - h) / 2;
               *big = rect(x, y, h * big_a, h);
               *small = rect(x + h * big_a + GAP, area.y, hs * small_a, hs);
            }
         }
         else
         {
            float k = 0.62f;
            h = area.w / big_a;
            if (h * (1 + k) + GAP > area.h) h = (area.h - GAP) / (1 + k);
            {
               float hs = h * k;
               float y = area.y;
               if (!touch_big)
               {
                  *big = rect(area.x + (area.w - h * big_a) / 2, y, h * big_a, h);
                  *small = rect(area.x + (area.w - hs * small_a) / 2, y + h + GAP, hs * small_a, hs);
               }
               else
               {
                  *small = rect(area.x + (area.w - hs * small_a) / 2, y, hs * small_a, hs);
                  *big = rect(area.x + (area.w - h * big_a) / 2, y + hs + GAP, h * big_a, h);
               }
            }
         }
         break;
      }
      default: /* superposés */
      {
         float maxa = d.aw > d.bw ? d.aw : d.bw;
         h = area.w / maxa;
         if (2 * h + GAP > area.h) h = (area.h - GAP) / 2;
         {
            float y = top_align ? area.y : area.y + (area.h - (2 * h + GAP)) / 2;
            *t = rect(area.x + (area.w - h * d.aw) / 2, y, h * d.aw, h);
            *b = rect(area.x + (area.w - h * d.bw) / 2, y + h + GAP, h * d.bw, h);
         }
         break;
      }
   }
}

static float screens_bottom(const astra_layout *l)
{
   float b = 0;
   int i;
   for (i = 0; i < l->screen_count; i++)
      if (l->screen[i].y + l->screen[i].h > b)
         b = l->screen[i].y + l->screen[i].h;
   return b;
}

/* Bouton menu : premier emplacement libre (ni commande, ni écran tactile,
 * ni image en portrait). */
static void choose_menu(astra_layout *l, const astra_rect *spots, int count, bool avoid_all_screens, float W, float H)
{
   int n, i, pass;
   l->menu_button = spots[count - 1];
   for (pass = 0; pass < 2; pass++)
   for (n = 0; n < count; n++)
   {
      bool free_spot = spots[n].w > 0 && spots[n].x >= 0 && spots[n].y >= 0 &&
            spots[n].x + spots[n].w <= W && spots[n].y + spots[n].h <= H;
      for (i = 0; free_spot && i < l->screen_count; i++)
         if (((avoid_all_screens && pass == 0) || i == l->touch_screen) && astra_rect_intersects(spots[n], l->screen[i], 0))
            free_spot = false;
      for (i = 0; free_spot && i < l->control_count; i++)
         if (astra_rect_intersects(spots[n], l->controls[i].rect, 0))
            free_spot = false;
      if (free_spot)
      {
         l->menu_button = spots[n];
         return;
      }
   }
}

void astra_layout_compute(const astra_layout_params *p, astra_layout *l)
{
   const char *sys = p->system ? p->system : "gb";
   bool dual = is(sys, "ds") || is(sys, "3ds");
   bool land = p->width > p->height;
   float W = p->width, H = p->height;
   float sl = p->safe_left, sr = p->safe_right, st = p->safe_top, sb = p->safe_bottom;
   float scale = p->image_scale > 0.5f && p->image_scale <= 1.0f ? p->image_scale : 1.0f;
   float aspect = p->aspect > 0.1f ? p->aspect : 4.0f / 3.0f;
   column_def cl, cr, cc;
   int mode = p->screen_mode;
   float gap = 8.0f;

   memset(l, 0, sizeof(*l));
   l->landscape = land;
   l->touch_screen = -1;
   if (mode < ASTRA_SCREENS_STACKED || mode > ASTRA_SCREENS_FOCUS_TOUCH)
      mode = land ? ASTRA_SCREENS_FOCUS : ASTRA_SCREENS_STACKED;
   l->resolved_mode = dual ? mode : ASTRA_SCREENS_STACKED;
   build_columns(sys, land, &cl, &cr, &cc);

   if (dual)
   {
      l->screen_count = 2;
      l->touch_screen = 1;
      astra_layout_sources(sys, &l->source[0], &l->source[1]);
   }
   else
   {
      l->screen_count = 1;
      l->source[0] = rect(0, 0, 1, 1);
   }

   if (!land)
   {
      /* ---------- Portrait : écrans en haut sur toute la largeur ---------- */
      float col_h = column_height(&cl, gap) > column_height(&cr, gap) ? column_height(&cl, gap) : column_height(&cr, gap);
      float need = p->show_controls ? col_h * 0.82f + 2 * M : 0;
      astra_rect area = rect(sl, st, W - sl - sr, H - st - sb - need);
      if (area.h < 120) area.h = 120;
      if (dual)
         place_dual(l, sys, mode, area, false, true);
      else
         l->screen[0] = fit(area, aspect, true);
      if (!p->show_controls)
      {
         /* Sans commandes : centrer l'ensemble verticalement. */
         float top = l->screen[0].y, bottom = screens_bottom(l), shift = (H - st - sb - (bottom - top)) / 2 + st - top;
         int i;
         for (i = 0; i < l->screen_count; i++)
            l->screen[i].y += shift;
      }
      {
         int i;
         for (i = 0; i < l->screen_count; i++)
            scale_rect(&l->screen[i], scale, p->show_controls);
      }

      if (p->show_controls)
      {
         float top = screens_bottom(l) + M, bottom = H - sb - M, avail = bottom - top;
         float u = 1.12f, wl = column_width(&cl), wr = column_width(&cr), wc = column_width(&cc);
         float lx, rx;
         if (avail / column_height(&cl, gap) < u) u = avail / column_height(&cl, gap);
         if (avail / column_height(&cr, gap) < u) u = avail / column_height(&cr, gap);
         /* Colonnes contre les bords, Select / Start au centre sans chevauchement. */
         if ((W - sl - sr - 4 * M) / (wl + wr + wc) < u) u = (W - sl - sr - 4 * M) / (wl + wr + wc);
         if (u < 0.5f) u = 0.5f;
         lx = sl + M + wl * u / 2;
         rx = W - sr - M - wr * u / 2;
         emit_column(l, sys, true, &cl, lx, top, bottom, u, gap * u);
         emit_column(l, sys, false, &cr, rx, top, bottom, u, gap * u);
         {
            float ch = column_height(&cc, 10 * u) * u;
            float cy = top + (bottom - top) * 0.62f - ch / 2;
            int i;
            if (cy + ch > bottom) cy = bottom - ch;
            if (cy < top) cy = top;
            for (i = 0; i < cc.count; i++)
            {
               emit_row(l, sys, true, cc.rows[i], ((lx + wl * u / 2) + (rx - wr * u / 2)) / 2, cy, u);
               cy += cc.rows[i].h * u + 10 * u;
            }
         }
      }
      {
         astra_rect spots[6];
         float sbot = screens_bottom(l);
         spots[0] = st >= MENU + 4 ? rect(W - sr - MENU - 12, (st - MENU) / 2, MENU, MENU) : rect(0, 0, 0, 0);
         spots[1] = rect(W / 2 - MENU / 2, sbot + 4, MENU, MENU);
         spots[2] = rect(W / 2 - MENU / 2, H - sb - MENU - 4, MENU, MENU);
         spots[3] = rect(sl + M, H - sb - MENU - 4, MENU, MENU);
         spots[4] = rect(W - sr - M - MENU, H - sb - MENU - 4, MENU, MENU);
         spots[5] = rect(W - sr - MENU - 4, 4, MENU, MENU);
         choose_menu(l, spots, 6, true, W, H);
      }
      return;
   }

   /* ---------- Paysage : pleine hauteur, commandes sur les côtés ---------- */
   {
      float col_top = M, col_bottom = H - sb - M;
      float avail = col_bottom - col_top;
      float u = 1.0f;
      float bandl, bandr;
      bool overlay = p->overlay_controls && p->show_controls;
      astra_rect area;

      if (avail / column_height(&cl, gap) < u) u = avail / column_height(&cl, gap);
      if (avail / column_height(&cr, gap) < u) u = avail / column_height(&cr, gap);
      if (u < 0.5f) u = 0.5f;
      bandl = p->show_controls ? column_width(&cl) * u + 2 * M : 0;
      bandr = p->show_controls ? column_width(&cr) * u + 2 * M : 0;

      if (dual)
      {
         if (mode == ASTRA_SCREENS_FOCUS && p->show_controls)
         {
            /* Grand écran du haut (non tactile) : peut passer sous la colonne gauche.
               Le petit écran tactile reste en haut à droite, au-dessus de la colonne droite. */
            float left = sl + (overlay ? 0 : bandl);
            float right_edge = W - sr - M;
            float rcol = column_width(&cr) * u;
            dual_units d = dual_shape(sys);
            float hb = (right_edge - left - GAP) / (d.aw + FOCUS_K * d.bw);
            float region, ws;
            astra_rect *big = &l->screen[0], *small = &l->screen[1];
            if (FOCUS_K * hb * d.bw < rcol)
               hb = (right_edge - left - GAP - rcol) / d.aw;
            if (hb > H)
               hb = H;
            ws = FOCUS_K * hb * d.bw;
            region = ws > rcol ? ws : rcol;
            *small = rect(right_edge - region / 2 - ws / 2, M, ws, FOCUS_K * hb);
            *big = rect(0, (H - hb) / 2, hb * d.aw, hb);
            big->x = left + ((right_edge - region - GAP) - left - big->w) / 2;
            if (big->x < left)
               big->x = left;
            l->controls_over_image = overlay;
            {
               int i;
               for (i = 0; i < 2; i++)
                  scale_rect(&l->screen[i], scale, false);
            }
            {
               float rtop = l->screen[1].y + l->screen[1].h + M;
               float ravail = col_bottom - rtop, ur = u;
               if (ravail / column_height(&cr, gap) < ur) ur = ravail / column_height(&cr, gap);
               if (ur < 0.45f) ur = 0.45f;
               emit_column(l, sys, true, &cl, sl + M + column_width(&cl) * u / 2, col_top, col_bottom, u, gap * u);
               emit_column(l, sys, false, &cr, W - sr - M - column_width(&cr) * ur / 2, rtop, col_bottom, ur, gap * ur);
            }
         }
         else
         {
            /* Les autres dispositions gardent l'écran tactile hors des commandes. */
            area = rect(sl + bandl, 0, W - sl - sr - bandl - bandr, H);
            place_dual(l, sys, mode, area, true, false);
            {
               int i;
               for (i = 0; i < 2; i++)
                  scale_rect(&l->screen[i], scale, false);
            }
            if (p->show_controls)
            {
               emit_column(l, sys, true, &cl, sl + M + column_width(&cl) * u / 2, col_top, col_bottom, u, gap * u);
               emit_column(l, sys, false, &cr, W - sr - M - column_width(&cr) * u / 2, col_top, col_bottom, u, gap * u);
            }
         }
      }
      else
      {
         area = overlay || !p->show_controls ? rect(sl, 0, W - sl - sr, H)
                                             : rect(sl + bandl, 0, W - sl - sr - bandl - bandr, H);
         l->screen[0] = fit(area, aspect, false);
         scale_rect(&l->screen[0], scale, false);
         l->controls_over_image = overlay;
         if (p->show_controls)
         {
            emit_column(l, sys, true, &cl, sl + M + column_width(&cl) * u / 2, col_top, col_bottom, u, gap * u);
            emit_column(l, sys, false, &cr, W - sr - M - column_width(&cr) * u / 2, col_top, col_bottom, u, gap * u);
         }
      }
      {
         astra_rect spots[6];
         spots[0] = rect(W / 2 - MENU / 2, 4, MENU, MENU);
         spots[1] = rect(sl + M, 4, MENU, MENU);
         spots[2] = rect(W - sr - M - MENU, 4, MENU, MENU);
         spots[3] = rect(sl + M, H - sb - MENU - 4, MENU, MENU);
         spots[4] = rect(W - sr - M - MENU, H - sb - MENU - 4, MENU, MENU);
         spots[5] = rect(W / 2 - MENU / 2, H - sb - MENU - 4, MENU, MENU);
         choose_menu(l, spots, 6, false, W, H);
      }
   }
}

bool astra_layout_touch_to_pointer(const astra_layout *l, float x, float y, short *px, short *py)
{
   astra_rect r, s;
   float u, v, fx, fy;
   if (!l || l->touch_screen < 0)
      return false;
   r = l->screen[l->touch_screen];
   s = l->source[l->touch_screen];
   if (r.w <= 0 || r.h <= 0)
      return false;
   u = (x - r.x) / r.w;
   v = (y - r.y) / r.h;
   if (u < 0 || v < 0 || u > 1 || v > 1)
      return false;
   fx = s.x + u * s.w;
   fy = s.y + v * s.h;
   if (px) *px = (short)lrintf((fx * 2.0f - 1.0f) * 32767.0f);
   if (py) *py = (short)lrintf((fy * 2.0f - 1.0f) * 32767.0f);
   return true;
}
