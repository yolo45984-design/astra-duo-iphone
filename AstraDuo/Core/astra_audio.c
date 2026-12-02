/* Astra Duo iPhone — anneau audio SPSC. GPL-3.0-or-later. */
#include "astra_audio.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static uint32_t *ring;              /* une trame = gauche (bas) + droite (haut) */
static size_t mask;
static _Atomic size_t head;         /* écrit par le producteur */
static _Atomic size_t tail;         /* écrit par le consommateur */
static _Atomic uint64_t dropped;
static _Atomic uint64_t underruns;

bool astra_audio_init(size_t capacity_frames)
{
   size_t size = 1;
   astra_audio_free();
   if (capacity_frames < 2)
      capacity_frames = 2;
   while (size < capacity_frames)
      size <<= 1;
   ring = (uint32_t*)calloc(size, sizeof(uint32_t));
   if (!ring)
      return false;
   mask = size - 1;
   atomic_store(&head, 0);
   atomic_store(&tail, 0);
   atomic_store(&dropped, 0);
   atomic_store(&underruns, 0);
   return true;
}

void astra_audio_free(void)
{
   free(ring);
   ring = NULL;
   mask = 0;
   atomic_store(&head, 0);
   atomic_store(&tail, 0);
}

void astra_audio_clear(void)
{
   /* Le consommateur rattrape le producteur : l'anneau devient vide. */
   atomic_store_explicit(&tail, atomic_load_explicit(&head, memory_order_acquire),
         memory_order_release);
}

size_t astra_audio_capacity(void)
{
   return ring ? mask + 1 : 0;
}

size_t astra_audio_queued(void)
{
   size_t h = atomic_load_explicit(&head, memory_order_acquire);
   size_t t = atomic_load_explicit(&tail, memory_order_acquire);
   return h - t;
}

size_t astra_audio_write(const int16_t *interleaved, size_t frames)
{
   size_t h, t, room, i;
   if (!ring || !interleaved || !frames)
      return 0;
   h    = atomic_load_explicit(&head, memory_order_relaxed);
   t    = atomic_load_explicit(&tail, memory_order_acquire);
   room = (mask + 1) - (h - t);
   if (frames > room)
   {
      atomic_fetch_add(&dropped, frames - room);
      frames = room;
   }
   for (i = 0; i < frames; i++)
   {
      uint16_t l = (uint16_t)interleaved[i * 2];
      uint16_t r = (uint16_t)interleaved[i * 2 + 1];
      ring[(h + i) & mask] = (uint32_t)l | ((uint32_t)r << 16);
   }
   atomic_store_explicit(&head, h + frames, memory_order_release);
   return frames;
}

size_t astra_audio_read_float(float *left, float *right, size_t frames, float volume)
{
   size_t h, t, avail, n, i;
   const float scale = volume / 32768.0f;
   if (!ring)
   {
      for (i = 0; i < frames; i++)
      {
         if (left) left[i] = 0.0f;
         if (right) right[i] = 0.0f;
      }
      return 0;
   }
   t     = atomic_load_explicit(&tail, memory_order_relaxed);
   h     = atomic_load_explicit(&head, memory_order_acquire);
   avail = h - t;
   n     = frames < avail ? frames : avail;
   for (i = 0; i < n; i++)
   {
      uint32_t v = ring[(t + i) & mask];
      int16_t l  = (int16_t)(v & 0xffff);
      int16_t r  = (int16_t)(v >> 16);
      if (left) left[i] = (float)l * scale;
      if (right) right[i] = (float)r * scale;
   }
   for (i = n; i < frames; i++)
   {
      if (left) left[i] = 0.0f;
      if (right) right[i] = 0.0f;
   }
   if (n < frames)
      atomic_fetch_add(&underruns, frames - n);
   atomic_store_explicit(&tail, t + n, memory_order_release);
   return n;
}

uint64_t astra_audio_dropped(void)
{
   return atomic_load(&dropped);
}

uint64_t astra_audio_underruns(void)
{
   return atomic_load(&underruns);
}

/* ---- Rééchantillonnage (fil audio uniquement) ---- */
static double rs_pos;        /* position fractionnaire entre prev et next */
static float  rs_prev[2], rs_next[2];
static bool   rs_primed;

void astra_audio_reset_resampler(void)
{
   rs_pos = 0.0;
   rs_prev[0] = rs_prev[1] = rs_next[0] = rs_next[1] = 0.0f;
   rs_primed = false;
}

static bool pull_frame(float *l, float *r, float volume)
{
   size_t t = atomic_load_explicit(&tail, memory_order_relaxed);
   size_t h = atomic_load_explicit(&head, memory_order_acquire);
   uint32_t v;
   if (!ring || h == t)
      return false;
   v  = ring[t & mask];
   *l = (float)(int16_t)(v & 0xffff) * (volume / 32768.0f);
   *r = (float)(int16_t)(v >> 16) * (volume / 32768.0f);
   atomic_store_explicit(&tail, t + 1, memory_order_release);
   return true;
}

void astra_audio_read_resampled(float *left, float *right, size_t out_frames,
      double in_rate, double out_rate, size_t target_frames, double max_deviation,
      float volume)
{
   size_t i;
   double ratio, fill, step;
   if (in_rate <= 0 || out_rate <= 0)
   {
      astra_audio_read_float(left, right, out_frames, volume);
      return;
   }
   /* Plus l'anneau est plein, plus on consomme vite (et inversement). */
   fill = target_frames ? ((double)astra_audio_queued() - (double)target_frames) / (double)target_frames : 0.0;
   if (fill > 1.0) fill = 1.0;
   if (fill < -1.0) fill = -1.0;
   ratio = (in_rate / out_rate) * (1.0 + max_deviation * fill);
   step  = ratio;

   if (!rs_primed)
   {
      if (!pull_frame(&rs_prev[0], &rs_prev[1], volume) || !pull_frame(&rs_next[0], &rs_next[1], volume))
      {
         for (i = 0; i < out_frames; i++)
         {
            if (left) left[i] = 0.0f;
            if (right) right[i] = 0.0f;
         }
         if (out_frames)
            atomic_fetch_add(&underruns, out_frames);
         return;
      }
      rs_primed = true;
      rs_pos = 0.0;
   }

   for (i = 0; i < out_frames; i++)
   {
      float a = (float)rs_pos;
      if (left)  left[i]  = rs_prev[0] + (rs_next[0] - rs_prev[0]) * a;
      if (right) right[i] = rs_prev[1] + (rs_next[1] - rs_prev[1]) * a;
      rs_pos += step;
      while (rs_pos >= 1.0)
      {
         float l, r;
         rs_pos -= 1.0;
         rs_prev[0] = rs_next[0];
         rs_prev[1] = rs_next[1];
         if (pull_frame(&l, &r, volume))
         {
            rs_next[0] = l;
            rs_next[1] = r;
         }
         else
         {
            /* Manque : on s'éteint doucement vers le silence. */
            rs_next[0] *= 0.5f;
            rs_next[1] *= 0.5f;
            atomic_fetch_add(&underruns, 1);
         }
      }
   }
}
