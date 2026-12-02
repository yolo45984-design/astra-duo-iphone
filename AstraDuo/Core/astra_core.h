/*
 * Astra Duo iPhone — frontal libretro indépendant de la plateforme.
 *
 * Toutes les fonctions astra_core_* (sauf les entrées astra_input_*) doivent
 * être appelées depuis le même fil : le fil d'émulation. Les entrées tactiles
 * et manettes sont écrites depuis n'importe quel fil par des opérations atomiques.
 * GPL-3.0-or-later.
 */
#ifndef ASTRA_CORE_H
#define ASTRA_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "libretro.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Services fournis par la plateforme (iOS : Metal, MoltenVK, JIT). */
typedef struct astra_platform
{
   void *ctx;
   /* Image logicielle déjà convertie en BGRA 8 bits (pitch = width * 4). */
   void (*video_sw)(void *ctx, const uint32_t *bgra, unsigned width, unsigned height);
   /* Image matérielle prête (après set_image côté Vulkan). */
   void (*video_hw)(void *ctx, unsigned width, unsigned height);
   /* Le moteur demande de réafficher l'image précédente. */
   void (*video_dupe)(void *ctx);
   /* Le moteur demande un contexte matériel ; renvoyer true pour l'accepter. */
   bool (*hw_render_request)(void *ctx, const struct retro_hw_render_callback *cb);
   /* Interface de négociation Vulkan fournie par le moteur (peut être NULL). */
   void (*hw_negotiation)(void *ctx, const struct retro_hw_render_context_negotiation_interface *iface);
   /* Interface matérielle à remettre au moteur (GET_HW_RENDER_INTERFACE). */
   const struct retro_hw_render_interface *(*hw_interface)(void *ctx);
   /* Contexte matériel préféré, ou RETRO_HW_CONTEXT_NONE. */
   enum retro_hw_context_type preferred_hw;
   /* Mémoire exécutable pour les recompilateurs (iOS 26 : StikDebug). */
   bool (*exec_mem_alloc)(void *ctx, struct retro_exec_mem_alloc *alloc);
   bool (*exec_mem_free)(void *ctx, struct retro_exec_mem_free *f);
   bool (*jit_capable)(void *ctx);
   /* Changement de fréquence ou de cadence demandé par le moteur. */
   void (*av_info_changed)(void *ctx, const struct retro_system_av_info *info);
   /* Message à afficher à l'utilisateur. */
   void (*message)(void *ctx, const char *text, unsigned duration_ms);
   /* Journal (déjà formaté). */
   void (*log)(void *ctx, int level, const char *text);
} astra_platform;

typedef struct astra_load_params
{
   const char *core_path;
   const char *rom_path;
   const char *system_dir;
   const char *save_dir;
   const char *log_path;        /* journal de session borné ; peut être NULL */
   unsigned    language;        /* RETRO_LANGUAGE_* */
} astra_load_params;

/* Options imposées avant le chargement ; elles remplacent les valeurs par défaut. */
void astra_core_clear_overrides(void);
void astra_core_set_override(const char *key, const char *value);

/* Charge le moteur et le jeu. Renvoie false et remplit err en cas d'échec. */
bool astra_core_load(const astra_load_params *params, const astra_platform *platform,
      char *err, size_t err_len);
/* Appelle context_reset du moteur une fois le contexte matériel prêt. */
void astra_core_hw_context_reset(void);
bool astra_core_uses_hw(void);
const struct retro_hw_render_callback *astra_core_hw_callback(void);

void astra_core_run_frame(void);
void astra_core_reset(void);
void astra_core_unload(void);
bool astra_core_loaded(void);
bool astra_core_shutdown_requested(void);

/* Options pendant la partie. */
bool astra_core_set_option(const char *key, const char *value);
const char *astra_core_get_option(const char *key);

/* Informations audio / vidéo actuelles. */
struct retro_system_av_info astra_core_av_info(void);
const char *astra_core_library_name(void);
const char *astra_core_library_version(void);

/* États et sauvegardes de cartouche. Écriture atomique (fichier temporaire). */
bool astra_core_save_state(const char *path);
bool astra_core_load_state(const char *path);
size_t astra_core_state_size(void);
bool astra_core_save_sram(const char *path, bool only_if_changed);
bool astra_core_load_sram(const char *path);
bool astra_core_set_controller(unsigned port, unsigned device);

/* Compteurs de diagnostic. */
uint64_t astra_core_frames_run(void);
uint64_t astra_core_frames_video(void);
size_t astra_core_last_log(char *out, size_t out_len);

/* Entrées (tout fil). Boutons : masque des RETRO_DEVICE_ID_JOYPAD_*. */
void astra_input_set_buttons(uint32_t mask);
void astra_input_press(unsigned id, bool pressed);
uint32_t astra_input_buttons(void);
/* index 0 = gauche, 1 = droite ; valeurs -32767..32767. */
void astra_input_set_analog(unsigned index, int16_t x, int16_t y);
/* Coordonnées libretro -0x7fff..0x7fff sur toute l'image du moteur. */
void astra_input_set_pointer(int16_t x, int16_t y, bool pressed);
void astra_input_release_all(void);

/* Utilitaire testable : conversions de pixels vers BGRA. */
void astra_convert_to_bgra(uint32_t *dst, const void *src, unsigned width, unsigned height,
      size_t pitch, enum retro_pixel_format format);

#ifdef __cplusplus
}
#endif
#endif
