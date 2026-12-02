/*
 * Astra Duo iPhone — géométrie des écrans de jeu et des commandes tactiles.
 * Les écrans occupent la plus grande surface possible (pleine largeur en
 * portrait, pleine hauteur en paysage) ; les commandes s'adaptent autour,
 * ou par-dessus l'image en paysage si l'option est choisie.
 * Unités : points iOS. GPL-3.0-or-later.
 */
#ifndef ASTRA_LAYOUT_H
#define ASTRA_LAYOUT_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct astra_rect
{
   float x, y, w, h;
} astra_rect;

typedef enum astra_screen_mode
{
   ASTRA_SCREENS_AUTO        = -1, /* superposés en portrait, principal + petit en paysage */
   ASTRA_SCREENS_STACKED     = 0,
   ASTRA_SCREENS_SIDE        = 1,
   ASTRA_SCREENS_FOCUS       = 2,  /* écran du haut agrandi, écran tactile réduit */
   ASTRA_SCREENS_FOCUS_TOUCH = 3   /* écran tactile agrandi, écran du haut réduit */
} astra_screen_mode;

typedef enum astra_control_kind
{
   ASTRA_SHAPE_ROUND = 0,
   ASTRA_SHAPE_PILL  = 1,
   ASTRA_SHAPE_DPAD  = 2,
   ASTRA_SHAPE_STICK = 3
} astra_control_kind;

/* Identifiants spéciaux en plus des RETRO_DEVICE_ID_JOYPAD_* (0..15). */
#define ASTRA_CONTROL_DPAD   100
#define ASTRA_CONTROL_STICK  101 /* analogique gauche (stick / circle pad) */
#define ASTRA_CONTROL_CSTICK 102 /* analogique droit (stick C) */

#define ASTRA_MAX_CONTROLS 24

typedef struct astra_control
{
   int        id;        /* RETRO_DEVICE_ID_JOYPAD_* ou ASTRA_CONTROL_* */
   int        shape;     /* astra_control_kind */
   char       label[8];
   astra_rect rect;
} astra_control;

typedef struct astra_layout_params
{
   float width, height;
   float safe_top, safe_bottom, safe_left, safe_right;
   const char *system;     /* "ds", "3ds", "gb", "gbc", "gba", "gc" */
   int   screen_mode;      /* astra_screen_mode */
   float aspect;           /* écran unique : rapport largeur / hauteur affiché */
   float image_scale;      /* 0,6 … 1,0 : taille de l'image */
   bool  show_controls;    /* false : manette branchée ou commandes masquées */
   bool  overlay_controls; /* paysage : commandes par-dessus l'image */
} astra_layout_params;

typedef struct astra_layout
{
   int        screen_count;
   astra_rect screen[2];   /* rectangles d'affichage */
   astra_rect source[2];   /* découpe normalisée (0..1) dans l'image du moteur */
   int        touch_screen;/* indice de l'écran tactile, -1 sinon */
   int        resolved_mode;
   bool       landscape;
   bool       controls_over_image;
   astra_rect menu_button;
   int        control_count;
   astra_control controls[ASTRA_MAX_CONTROLS];
} astra_layout;

void astra_layout_compute(const astra_layout_params *p, astra_layout *out);

/* Découpe des deux écrans dans l'image du moteur (DS : 256×384, 3DS : 400×480). */
void astra_layout_sources(const char *system, astra_rect *top, astra_rect *bottom);

/* Conversion d'un toucher (points) en coordonnées pointeur libretro. */
bool astra_layout_touch_to_pointer(const astra_layout *l, float x, float y,
      short *px, short *py);

bool astra_rect_intersects(astra_rect a, astra_rect b, float tolerance);
bool astra_rect_contains(astra_rect r, float x, float y);

#ifdef __cplusplus
}
#endif
#endif
