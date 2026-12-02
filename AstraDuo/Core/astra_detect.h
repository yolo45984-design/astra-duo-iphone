/*
 * Astra Duo iPhone — reconnaissance des fichiers de jeu par leur contenu.
 * Reprend les contrôles de l'édition Android 1.6.0 pour les consoles gardées
 * sur iPhone (DS, 3DS, Game Boy / Color / Advance, GameCube).
 * GPL-3.0-or-later.
 */
#ifndef ASTRA_DETECT_H
#define ASTRA_DETECT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum astra_kind
{
   ASTRA_KIND_UNKNOWN = 0,
   ASTRA_KIND_EMPTY,
   ASTRA_KIND_ZIP,
   ASTRA_KIND_7Z,
   ASTRA_KIND_RAR,
   ASTRA_KIND_GZIP,
   ASTRA_KIND_HTML,
   ASTRA_KIND_DS,
   ASTRA_KIND_3DS_CCI,
   ASTRA_KIND_3DS_CXI,
   ASTRA_KIND_3DSX,
   ASTRA_KIND_GB,
   ASTRA_KIND_GBC,
   ASTRA_KIND_GBA,
   ASTRA_KIND_GC_DISC,
   ASTRA_KIND_GC_RVZ,
   ASTRA_KIND_GC_GCZ,
   ASTRA_KIND_GC_CISO,
   ASTRA_KIND_WII,
   ASTRA_KIND_SWITCH,
   ASTRA_KIND_WIIU,
   ASTRA_KIND_PS3,
   ASTRA_KIND_CIA
} astra_kind;

/* Nombre d'octets d'en-tête à fournir pour une reconnaissance complète. */
#define ASTRA_DETECT_HEADER 0x4000

/* head : début du fichier ; ext : extension en minuscules sans point (peut être ""). */
astra_kind astra_detect(const uint8_t *head, size_t len, const char *ext);

/* Console associée : "ds", "3ds", "gb", "gbc", "gba", "gc" ou NULL. */
const char *astra_kind_system(astra_kind kind);

/* Console déduite de la seule extension (homebrew .dol, .app, etc.). */
const char *astra_system_for_extension(const char *ext);

/* Message d'explication en français pour un fichier refusé (NULL si accepté). */
const char *astra_kind_refusal(astra_kind kind, const char *ext);

/* Code de jeu (série) utilisé pour les jaquettes ; out vide si inconnu. */
void astra_rom_code(const char *path, const char *system, char *out, size_t out_len);

/* Contrôle d'un exécutable GameCube .dol (sections dans la mémoire de la console). */
bool astra_dol_valid(const uint8_t *head, size_t len, uint64_t file_size);

#ifdef __cplusplus
}
#endif
#endif
