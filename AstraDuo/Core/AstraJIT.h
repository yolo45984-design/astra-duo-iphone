/*
 * Astra Duo iPhone — mémoire exécutable pour les recompilateurs (JIT).
 *
 * Sur iOS 26 et suivants (puces avec TXM), une page ne peut être exécutée
 * qu'après qu'un débogueur l'a « bénie ». StikDebug le fait avec son script
 * universal.js (protocole brk #0xf00d). Astra réserve une grande zone au
 * démarrage, la fait bénir en une fois, puis libère le débogueur.
 * Adapté de RetroArch pkg/apple/JITSupport.m (GPL-3.0, d'après UTM).
 * GPL-3.0-or-later.
 */
#ifndef ASTRA_JIT_H
#define ASTRA_JIT_H

#include <stdbool.h>
#include <stddef.h>
#include "libretro.h"

#ifdef __cplusplus
extern "C" {
#endif

/* À appeler au tout début de main(), avant UIApplicationMain. */
void astra_jit_boot(void);

/* JIT réellement utilisable dans ce processus. */
bool astra_jit_available(void);

/* L'application est signée pour pouvoir être déboguée (Sideloadly, Xcode). */
bool astra_jit_possible(void);

/* Réponse à RETRO_ENVIRONMENT_GET_JIT_CAPABLE (fausse sur iOS 26, comme RetroArch). */
bool astra_jit_capable_query(void);

/* Phrase d'état pour l'interface. */
const char *astra_jit_status(void);

bool astra_exec_mem_alloc(struct retro_exec_mem_alloc *alloc);
bool astra_exec_mem_free(struct retro_exec_mem_free *f);
/* Fin de partie : libère les allocations hors réserve et remet la réserve à zéro. */
void astra_exec_mem_reset(void);

#ifdef __cplusplus
}
#endif
#endif
