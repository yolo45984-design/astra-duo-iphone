/*
 * Astra Duo iPhone — anneau audio stéréo à un producteur et un consommateur.
 * Le moteur écrit des échantillons int16 entrelacés ; la sortie audio iOS lit
 * des flottants non entrelacés depuis son fil temps réel, sans verrou.
 * GPL-3.0-or-later.
 */
#ifndef ASTRA_AUDIO_H
#define ASTRA_AUDIO_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Capacité en trames stéréo (arrondie à la puissance de deux supérieure). */
bool   astra_audio_init(size_t capacity_frames);
void   astra_audio_free(void);
void   astra_audio_clear(void);

/* Producteur (fil d'émulation). Les trames qui ne tiennent pas sont ignorées. */
size_t astra_audio_write(const int16_t *interleaved, size_t frames);

/* Consommateur (fil audio). Complète par du silence en cas de manque.
 * Renvoie le nombre de trames réellement lues. */
size_t astra_audio_read_float(float *left, float *right, size_t frames, float volume);

/* Consommateur avec rééchantillonnage linéaire vers out_rate et contrôle
 * dynamique du débit : le rapport varie d'au plus max_deviation (ex. 0,005)
 * pour garder l'anneau autour de target_frames. */
void   astra_audio_read_resampled(float *left, float *right, size_t out_frames,
      double in_rate, double out_rate, size_t target_frames, double max_deviation,
      float volume);
void   astra_audio_reset_resampler(void);

/* Trames en attente de lecture. */
size_t astra_audio_queued(void);
size_t astra_audio_capacity(void);

/* Compteurs de diagnostic : trames perdues (anneau plein) et manquantes (anneau vide). */
uint64_t astra_audio_dropped(void);
uint64_t astra_audio_underruns(void);

#ifdef __cplusplus
}
#endif
#endif
