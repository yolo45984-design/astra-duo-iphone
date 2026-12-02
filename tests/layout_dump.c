/* Sortie JSON de la géométrie (iPhone 18 Pro Max) pour l'aperçu illustré. */
#include "../AstraDuo/Core/astra_layout.h"
#include <stdio.h>
#include <string.h>
int main(void)
{
   const char *systems[] = { "ds", "3ds", "gba", "gc" };
   float aspects[] = { 0, 0, 1.5f, 4.0f / 3.0f };
   int s, land, i, first = 1;
   printf("[");
   for (s = 0; s < 4; s++)
      for (land = 0; land < 2; land++)
      {
         astra_layout_params p; astra_layout l;
         memset(&p, 0, sizeof(p));
         p.width = land ? 956 : 440; p.height = land ? 440 : 956;
         p.safe_top = land ? 0 : 62; p.safe_bottom = land ? 21 : 34; p.safe_left = p.safe_right = land ? 62 : 0;
         p.system = systems[s]; p.screen_mode = -1; p.aspect = aspects[s]; p.image_scale = 1; p.show_controls = 1; p.overlay_controls = 1;
         astra_layout_compute(&p, &l);
         printf("%s{\"system\":\"%s\",\"land\":%d,\"w\":%g,\"h\":%g,\"screens\":[", first ? "" : ",", systems[s], land, p.width, p.height);
         first = 0;
         for (i = 0; i < l.screen_count; i++)
            printf("%s[%g,%g,%g,%g]", i ? "," : "", l.screen[i].x, l.screen[i].y, l.screen[i].w, l.screen[i].h);
         printf("],\"touch\":%d,\"menu\":[%g,%g,%g,%g],\"controls\":[", l.touch_screen, l.menu_button.x, l.menu_button.y, l.menu_button.w, l.menu_button.h);
         for (i = 0; i < l.control_count; i++)
            printf("%s{\"l\":\"%s\",\"s\":%d,\"id\":%d,\"r\":[%g,%g,%g,%g]}", i ? "," : "", l.controls[i].label, l.controls[i].shape, l.controls[i].id,
                  l.controls[i].rect.x, l.controls[i].rect.y, l.controls[i].rect.w, l.controls[i].rect.h);
         printf("]}");
      }
   printf("]\n");
   return 0;
}
