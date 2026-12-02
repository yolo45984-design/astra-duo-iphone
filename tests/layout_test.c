/*
 * Essai de la géométrie iPhone : écrans et commandes pour plusieurs iPhone,
 * les deux orientations, toutes les consoles et toutes les dispositions.
 */
#include "../AstraDuo/Core/astra_layout.h"
#include "../AstraDuo/Core/libretro.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct { const char *name; float w, h, top, bottom, land_side, land_bottom; } device;

static const device devices[] = {
   { "iPhone 18 Pro Max", 440, 956, 62, 34, 62, 21 },
   { "iPhone 18 Pro",     402, 874, 62, 34, 62, 21 },
   { "iPhone 16",         393, 852, 59, 34, 59, 21 },
   { "iPhone SE",         375, 667, 20,  0,  0,  0 },
};

static int failures, assertions;
static char context[256];
#define CHECK(cond, ...) do { assertions++; if (!(cond)) { failures++; if (failures < 25) { printf("ÉCHEC [%s] ", context); printf(__VA_ARGS__); printf("\n"); } } } while (0)

/* Deux boutons ronds se touchent si leurs cercles se recouvrent. */
static bool controls_overlap(const astra_control *a, const astra_control *b)
{
   if (a->shape == ASTRA_SHAPE_ROUND && b->shape == ASTRA_SHAPE_ROUND)
   {
      float ax = a->rect.x + a->rect.w / 2, ay = a->rect.y + a->rect.h / 2;
      float bx = b->rect.x + b->rect.w / 2, by = b->rect.y + b->rect.h / 2;
      float d = sqrtf((ax - bx) * (ax - bx) + (ay - by) * (ay - by));
      return d + 0.5f < (a->rect.w + b->rect.w) / 2;
   }
   return astra_rect_intersects(a->rect, b->rect, 0.5f);
}

static float aspect_of(const char *sys, int screen)
{
   if (!strcmp(sys, "3ds")) return screen == 0 ? 400.0f / 240.0f : 320.0f / 240.0f;
   if (!strcmp(sys, "ds")) return 256.0f / 192.0f;
   if (!strcmp(sys, "gba")) return 1.5f;
   if (!strcmp(sys, "gb") || !strcmp(sys, "gbc")) return 160.0f / 144.0f;
   return 4.0f / 3.0f;
}

static void verify(const device *d, bool land, const char *sys, int mode, float scale, bool show, bool overlay, float aspect)
{
   astra_layout_params p;
   astra_layout l;
   float W = land ? d->h : d->w, H = land ? d->w : d->h;
   float st = land ? 0 : d->top, sb = land ? d->land_bottom : d->bottom;
   float sl = land ? d->land_side : 0, sr = land ? d->land_side : 0;
   int i, j;
   memset(&p, 0, sizeof(p));
   p.width = W; p.height = H;
   p.safe_top = st; p.safe_bottom = sb; p.safe_left = sl; p.safe_right = sr;
   p.system = sys; p.screen_mode = mode; p.aspect = aspect; p.image_scale = scale;
   p.show_controls = show; p.overlay_controls = overlay;
   astra_layout_compute(&p, &l);
   snprintf(context, sizeof(context), "%s %s %s mode=%d échelle=%.2f cmd=%d dessus=%d",
         d->name, land ? "paysage" : "portrait", sys, mode, scale, show, overlay);

   CHECK(l.screen_count == ((!strcmp(sys, "ds") || !strcmp(sys, "3ds")) ? 2 : 1), "nombre d'écrans %d", l.screen_count);
   for (i = 0; i < l.screen_count; i++)
   {
      astra_rect s = l.screen[i];
      float expect = l.screen_count == 2 ? aspect_of(sys, i) : aspect;
      CHECK(s.w > 40 && s.h > 30, "écran %d trop petit %.0fx%.0f", i, s.w, s.h);
      CHECK(fabsf(s.w / s.h - expect) / expect < 0.01f, "proportions écran %d : %.3f au lieu de %.3f", i, s.w / s.h, expect);
      CHECK(s.x >= sl - 0.5f && s.x + s.w <= W - sr + 0.5f, "écran %d hors zone sûre horizontale (%.1f..%.1f)", i, s.x, s.x + s.w);
      CHECK(s.y >= -0.5f && s.y + s.h <= H + 0.5f, "écran %d hors de la vue", i);
      if (!land)
         CHECK(s.y >= st - 0.5f && s.y + s.h <= H - sb + 0.5f, "écran %d sous l'île / l'indicateur", i);
   }
   if (l.screen_count == 2)
      CHECK(!astra_rect_intersects(l.screen[0], l.screen[1], 0.5f), "les deux écrans se chevauchent");

   CHECK(show ? l.control_count > 0 : l.control_count == 0, "nombre de commandes %d", l.control_count);
   for (i = 0; i < l.control_count; i++)
   {
      astra_rect c = l.controls[i].rect;
      const char *n = l.controls[i].label[0] ? l.controls[i].label : (l.controls[i].id == ASTRA_CONTROL_DPAD ? "croix" : "stick");
      CHECK(c.x >= sl - 0.5f && c.y >= st - 0.5f && c.x + c.w <= W - sr + 0.5f && c.y + c.h <= H - sb + 0.5f,
            "%s hors zone sûre (%.0f,%.0f %.0fx%.0f)", n, c.x, c.y, c.w, c.h);
      for (j = i + 1; j < l.control_count; j++)
         CHECK(!controls_overlap(&l.controls[i], &l.controls[j]), "%s chevauche %s", n, l.controls[j].label);
      if (l.touch_screen >= 0)
         CHECK(!astra_rect_intersects(c, l.screen[l.touch_screen], 0.5f), "%s couvre l'écran tactile", n);
      if (!l.controls_over_image)
         for (j = 0; j < l.screen_count; j++)
            CHECK(!astra_rect_intersects(c, l.screen[j], 0.5f), "%s couvre l'écran %d", n, j);
      if (l.controls[i].shape == ASTRA_SHAPE_ROUND)
         CHECK(c.w >= 34, "bouton %s trop petit (%.0f)", n, c.w);
      if (l.controls[i].shape == ASTRA_SHAPE_DPAD)
         CHECK(c.w >= 76, "croix trop petite (%.0f)", c.w);
   }
   {
      astra_rect m = l.menu_button;
      CHECK(m.w >= 36 && m.x >= 0 && m.y >= 0 && m.x + m.w <= W && m.y + m.h <= H, "bouton menu hors vue");
      for (i = 0; i < l.control_count; i++)
         CHECK(!astra_rect_intersects(m, l.controls[i].rect, 0.5f), "menu chevauche %s", l.controls[i].label);
      if (l.touch_screen >= 0)
         CHECK(!astra_rect_intersects(m, l.screen[l.touch_screen], 0.5f), "menu couvre l'écran tactile");
   }
   /* Le toucher au centre de l'écran tactile donne le centre de sa découpe. */
   if (l.touch_screen >= 0)
   {
      astra_rect s = l.screen[l.touch_screen], src = l.source[l.touch_screen];
      short px = 0, py = 0;
      CHECK(astra_layout_touch_to_pointer(&l, s.x + s.w / 2, s.y + s.h / 2, &px, &py), "toucher central refusé");
      CHECK(fabsf(px / 32767.0f - ((src.x + src.w / 2) * 2 - 1)) < 0.01f &&
            fabsf(py / 32767.0f - ((src.y + src.h / 2) * 2 - 1)) < 0.01f, "toucher central converti (%d,%d)", px, py);
      CHECK(!astra_layout_touch_to_pointer(&l, s.x - 5, s.y - 5, &px, &py), "toucher hors écran accepté");
   }
}

static void report(void)
{
   /* Tailles sur iPhone 18 Pro Max comparées à l'édition Galaxy S24 Ultra (412×915 dp). */
   static const struct { const char *sys; float aspect; } systems[] = {
      { "ds", 0 }, { "3ds", 0 }, { "gba", 1.5f }, { "gb", 160.0f / 144.0f }, { "gc", 4.0f / 3.0f } };
   unsigned k;
   printf("\nTaille des écrans sur iPhone 18 Pro Max (points) :\n");
   for (k = 0; k < sizeof(systems) / sizeof(systems[0]); k++)
   {
      int land;
      for (land = 0; land < 2; land++)
      {
         astra_layout_params p;
         astra_layout l;
         memset(&p, 0, sizeof(p));
         p.width = land ? 956 : 440; p.height = land ? 440 : 956;
         p.safe_top = land ? 0 : 62; p.safe_bottom = land ? 21 : 34; p.safe_left = p.safe_right = land ? 62 : 0;
         p.system = systems[k].sys; p.screen_mode = -1; p.aspect = systems[k].aspect;
         p.image_scale = 1.0f; p.show_controls = true; p.overlay_controls = true;
         astra_layout_compute(&p, &l);
         printf("  %-4s %-8s écran principal %3.0f × %3.0f", systems[k].sys, land ? "paysage" : "portrait",
               l.screen[0].w, l.screen[0].h);
         if (l.screen_count == 2)
            printf(" · tactile %3.0f × %3.0f", l.screen[1].w, l.screen[1].h);
         printf("\n");
      }
   }
}

int main(void)
{
   static const char *systems[] = { "ds", "3ds", "gb", "gbc", "gba", "gc" };
   static const int modes[] = { -1, 0, 1, 2, 3 };
   static const float scales[] = { 1.0f, 0.85f };
   unsigned d, s, m, k;
   int land, show, overlay, configs = 0;
   for (d = 0; d < sizeof(devices) / sizeof(devices[0]); d++)
      for (land = 0; land < 2; land++)
         for (s = 0; s < 6; s++)
            for (m = 0; m < 5; m++)
               for (k = 0; k < 2; k++)
                  for (show = 0; show < 2; show++)
                     for (overlay = 0; overlay < 2; overlay++)
                     {
                        bool dual = !strcmp(systems[s], "ds") || !strcmp(systems[s], "3ds");
                        if (!dual && m > 0)
                           continue;
                        verify(&devices[d], land, systems[s], modes[m], scales[k], show, overlay, aspect_of(systems[s], 0));
                        configs++;
                        if (!strcmp(systems[s], "gc"))
                        {
                           verify(&devices[d], land, systems[s], modes[m], scales[k], show, overlay, 16.0f / 9.0f);
                           configs++;
                        }
                     }
   report();
   printf("\nGéométrie : %d configurations, %d assertions, %d échec(s)\n", configs, assertions, failures);
   return failures ? 1 : 0;
}
