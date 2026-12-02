/*
 * Astra Duo iPhone — frontal libretro.
 * Charge un moteur libretro (dylib), répond à ses demandes d'environnement,
 * convertit l'image, transmet le son à l'anneau audio et expose les entrées.
 * GPL-3.0-or-later.
 */
#if !defined(__APPLE__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "astra_core.h"
#include "astra_audio.h"

#include <dlfcn.h>
#include <errno.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define ASTRA_MAX_OPTIONS 512
#define ASTRA_MAX_OVERRIDES 96
#define ASTRA_LOG_RING 48
#define ASTRA_LOG_LIMIT (1024 * 1024)

/* ------------------------------------------------------------------------ */
/* Symboles du moteur                                                         */

typedef struct core_symbols
{
   void (*retro_init)(void);
   void (*retro_deinit)(void);
   unsigned (*retro_api_version)(void);
   void (*retro_get_system_info)(struct retro_system_info *);
   void (*retro_get_system_av_info)(struct retro_system_av_info *);
   void (*retro_set_environment)(retro_environment_t);
   void (*retro_set_video_refresh)(retro_video_refresh_t);
   void (*retro_set_audio_sample)(retro_audio_sample_t);
   void (*retro_set_audio_sample_batch)(retro_audio_sample_batch_t);
   void (*retro_set_input_poll)(retro_input_poll_t);
   void (*retro_set_input_state)(retro_input_state_t);
   void (*retro_set_controller_port_device)(unsigned, unsigned);
   void (*retro_reset)(void);
   void (*retro_run)(void);
   size_t (*retro_serialize_size)(void);
   bool (*retro_serialize)(void *, size_t);
   bool (*retro_unserialize)(const void *, size_t);
   bool (*retro_load_game)(const struct retro_game_info *);
   void (*retro_unload_game)(void);
   void *(*retro_get_memory_data)(unsigned);
   size_t (*retro_get_memory_size)(unsigned);
} core_symbols;

typedef struct option_entry
{
   char *key;
   char *value;
   char *fallback;
} option_entry;

typedef struct override_entry
{
   char *key;
   char *value;
} override_entry;

static struct
{
   void *handle;
   core_symbols sym;
   astra_platform platform;
   struct retro_system_info info;
   struct retro_system_av_info av;
   enum retro_pixel_format pixel_format;
   struct retro_hw_render_callback hw;
   bool hw_requested;
   bool hw_reset_done;
   bool loaded;
   bool game_loaded;
   bool shutdown;
   bool options_dirty;
   unsigned language;
   uint64_t quirks;
   char system_dir[1024];
   char save_dir[1024];
   char core_path[1024];
   char rom_path[1024];
   void *rom_data;
   size_t rom_size;
   uint32_t *bgra;
   size_t bgra_capacity;
   struct retro_frame_time_callback frame_time;
   option_entry options[ASTRA_MAX_OPTIONS];
   unsigned option_count;
   uint8_t *sram_snapshot;
   size_t sram_snapshot_size;
   uint64_t frames_run;
   uint64_t frames_video;
   FILE *log_file;
   long log_written;
   char log_ring[ASTRA_LOG_RING][240];
   unsigned log_ring_next;
   unsigned log_ring_count;
} S;

static override_entry overrides[ASTRA_MAX_OVERRIDES];
static unsigned override_count;

/* Entrées partagées entre fils. */
static _Atomic uint32_t in_buttons;
static _Atomic int32_t in_analog[2];   /* x (16 bits bas) | y (16 bits haut) */
static _Atomic int32_t in_pointer;     /* idem */
static _Atomic bool in_pointer_pressed;

/* ------------------------------------------------------------------------ */
/* Journal                                                                    */

static void astra_log(int level, const char *fmt, ...)
{
   char text[1024];
   va_list ap;
   va_start(ap, fmt);
   vsnprintf(text, sizeof(text), fmt, ap);
   va_end(ap);

   {
      size_t len = strlen(text);
      while (len && (text[len - 1] == '\n' || text[len - 1] == '\r'))
         text[--len] = '\0';
   }
   if (!text[0])
      return;

   if (level >= RETRO_LOG_WARN)
   {
      snprintf(S.log_ring[S.log_ring_next], sizeof(S.log_ring[0]), "%.239s", text);
      S.log_ring_next = (S.log_ring_next + 1) % ASTRA_LOG_RING;
      if (S.log_ring_count < ASTRA_LOG_RING)
         S.log_ring_count++;
   }
   if (S.log_file && S.log_written < ASTRA_LOG_LIMIT)
   {
      static const char *names[] = { "DEBUG", "INFO", "WARN", "ERROR" };
      int n = fprintf(S.log_file, "[%s] %s\n",
            names[level < 0 ? 0 : level > 3 ? 3 : level], text);
      if (n > 0)
         S.log_written += n;
      if (level >= RETRO_LOG_WARN)
         fflush(S.log_file);
   }
   if (S.platform.log)
      S.platform.log(S.platform.ctx, level, text);
}

static void RETRO_CALLCONV core_log(enum retro_log_level level, const char *fmt, ...)
{
   char text[1024];
   va_list ap;
   if (level < RETRO_LOG_INFO)
      return;
   va_start(ap, fmt);
   vsnprintf(text, sizeof(text), fmt, ap);
   va_end(ap);
   astra_log((int)level, "%s", text);
}

size_t astra_core_last_log(char *out, size_t out_len)
{
   size_t used = 0;
   unsigned i, start;
   if (!out || !out_len)
      return 0;
   out[0] = '\0';
   start = (S.log_ring_next + ASTRA_LOG_RING - S.log_ring_count) % ASTRA_LOG_RING;
   for (i = 0; i < S.log_ring_count; i++)
   {
      const char *line = S.log_ring[(start + i) % ASTRA_LOG_RING];
      int n = snprintf(out + used, out_len - used, "%s\n", line);
      if (n < 0 || (size_t)n >= out_len - used)
         break;
      used += (size_t)n;
   }
   return used;
}

/* ------------------------------------------------------------------------ */
/* Options                                                                    */

static char *dup_str(const char *s)
{
   size_t n;
   char *d;
   if (!s)
      return NULL;
   n = strlen(s) + 1;
   d = (char*)malloc(n);
   if (d)
      memcpy(d, s, n);
   return d;
}

static const char *override_for(const char *key)
{
   unsigned i;
   for (i = 0; i < override_count; i++)
      if (!strcmp(overrides[i].key, key))
         return overrides[i].value;
   return NULL;
}

void astra_core_clear_overrides(void)
{
   unsigned i;
   for (i = 0; i < override_count; i++)
   {
      free(overrides[i].key);
      free(overrides[i].value);
   }
   override_count = 0;
}

void astra_core_set_override(const char *key, const char *value)
{
   unsigned i;
   if (!key || !value)
      return;
   for (i = 0; i < override_count; i++)
      if (!strcmp(overrides[i].key, key))
      {
         free(overrides[i].value);
         overrides[i].value = dup_str(value);
         return;
      }
   if (override_count >= ASTRA_MAX_OVERRIDES)
      return;
   overrides[override_count].key   = dup_str(key);
   overrides[override_count].value = dup_str(value);
   override_count++;
}

static option_entry *find_option(const char *key)
{
   unsigned i;
   for (i = 0; i < S.option_count; i++)
      if (!strcmp(S.options[i].key, key))
         return &S.options[i];
   return NULL;
}

static void free_options(void)
{
   unsigned i;
   for (i = 0; i < S.option_count; i++)
   {
      free(S.options[i].key);
      free(S.options[i].value);
      free(S.options[i].fallback);
   }
   S.option_count = 0;
}

/* Une valeur imposée n'est retenue que si le moteur la propose (liste non vide). */
static bool value_allowed(const char *value, const char *const *values, unsigned count)
{
   unsigned i;
   if (!count)
      return true;
   for (i = 0; i < count; i++)
      if (values[i] && !strcmp(values[i], value))
         return true;
   return false;
}

static void declare_option(const char *key, const char *fallback,
      const char *const *values, unsigned count)
{
   option_entry *e;
   const char *chosen;
   const char *forced;
   if (!key || !*key)
      return;
   forced = override_for(key);
   chosen = fallback ? fallback : (count ? values[0] : "");
   if (forced)
   {
      if (value_allowed(forced, values, count))
         chosen = forced;
      else
         astra_log(RETRO_LOG_WARN, "Option %s : valeur « %s » refusée par le moteur, défaut « %s »",
               key, forced, chosen);
   }
   e = find_option(key);
   if (!e)
   {
      if (S.option_count >= ASTRA_MAX_OPTIONS)
         return;
      e = &S.options[S.option_count++];
      e->key      = dup_str(key);
      e->value    = NULL;
      e->fallback = NULL;
   }
   free(e->value);
   free(e->fallback);
   e->value    = dup_str(chosen);
   e->fallback = dup_str(fallback ? fallback : chosen);
   S.options_dirty = true;
}

/* Format historique « Description; a|b|c » : la première valeur est le défaut. */
static void declare_legacy(const struct retro_variable *vars)
{
   for (; vars && vars->key; vars++)
   {
      const char *values[RETRO_NUM_CORE_OPTION_VALUES_MAX];
      char buffer[4096];
      unsigned count = 0;
      const char *list = vars->value ? strchr(vars->value, ';') : NULL;
      char *p;
      if (!list)
      {
         declare_option(vars->key, "", NULL, 0);
         continue;
      }
      list++;
      while (*list == ' ')
         list++;
      snprintf(buffer, sizeof(buffer), "%s", list);
      p = buffer;
      while (p && count < RETRO_NUM_CORE_OPTION_VALUES_MAX)
      {
         char *bar = strchr(p, '|');
         if (bar)
            *bar = '\0';
         values[count++] = p;
         p = bar ? bar + 1 : NULL;
      }
      declare_option(vars->key, count ? values[0] : "", values, count);
   }
}

static void declare_v1(const struct retro_core_option_definition *defs)
{
   for (; defs && defs->key; defs++)
   {
      const char *values[RETRO_NUM_CORE_OPTION_VALUES_MAX];
      unsigned count = 0;
      while (count < RETRO_NUM_CORE_OPTION_VALUES_MAX && defs->values[count].value)
      {
         values[count] = defs->values[count].value;
         count++;
      }
      declare_option(defs->key, defs->default_value ? defs->default_value :
            (count ? values[0] : ""), values, count);
   }
}

static void declare_v2(const struct retro_core_options_v2 *opts)
{
   const struct retro_core_option_v2_definition *defs;
   if (!opts)
      return;
   for (defs = opts->definitions; defs && defs->key; defs++)
   {
      const char *values[RETRO_NUM_CORE_OPTION_VALUES_MAX];
      unsigned count = 0;
      while (count < RETRO_NUM_CORE_OPTION_VALUES_MAX && defs->values[count].value)
      {
         values[count] = defs->values[count].value;
         count++;
      }
      declare_option(defs->key, defs->default_value ? defs->default_value :
            (count ? values[0] : ""), values, count);
   }
}

bool astra_core_set_option(const char *key, const char *value)
{
   option_entry *e;
   if (!key || !value)
      return false;
   astra_core_set_override(key, value);
   e = find_option(key);
   if (!e)
      return false;
   if (e->value && !strcmp(e->value, value))
      return true;
   free(e->value);
   e->value = dup_str(value);
   S.options_dirty = true;
   return true;
}

const char *astra_core_get_option(const char *key)
{
   option_entry *e = key ? find_option(key) : NULL;
   if (e)
      return e->value;
   return key ? override_for(key) : NULL;
}

/* ------------------------------------------------------------------------ */
/* Interfaces auxiliaires                                                     */

static retro_time_t RETRO_CALLCONV perf_time_usec(void)
{
   struct timespec ts;
   clock_gettime(CLOCK_MONOTONIC, &ts);
   return (retro_time_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static retro_perf_tick_t RETRO_CALLCONV perf_counter(void)
{
   struct timespec ts;
   clock_gettime(CLOCK_MONOTONIC, &ts);
   return (retro_perf_tick_t)ts.tv_sec * 1000000000ull + (retro_perf_tick_t)ts.tv_nsec;
}

static uint64_t RETRO_CALLCONV perf_cpu_features(void)
{
#if defined(__aarch64__) || defined(__arm64__)
   return RETRO_SIMD_NEON | RETRO_SIMD_ASIMD;
#else
   return 0;
#endif
}

static void RETRO_CALLCONV perf_register(struct retro_perf_counter *c)
{
   if (c)
      c->registered = true;
}

static void RETRO_CALLCONV perf_start(struct retro_perf_counter *c)
{
   if (c)
   {
      c->call_cnt++;
      c->start = perf_counter();
   }
}

static void RETRO_CALLCONV perf_stop(struct retro_perf_counter *c)
{
   if (c)
      c->total += perf_counter() - c->start;
}

static void RETRO_CALLCONV perf_log(void)
{
}

static bool RETRO_CALLCONV rumble_set(unsigned port, enum retro_rumble_effect effect, uint16_t strength)
{
   (void)port; (void)effect; (void)strength;
   return true;
}

/* ------------------------------------------------------------------------ */
/* Environnement                                                              */

static bool RETRO_CALLCONV environment(unsigned cmd, void *data)
{
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_CAN_DUPE:
         if (!data) return false;
         *(bool*)data = true;
         return true;

      case RETRO_ENVIRONMENT_SET_MESSAGE:
      {
         const struct retro_message *m = (const struct retro_message*)data;
         if (m && m->msg)
         {
            astra_log(RETRO_LOG_INFO, "Message : %s", m->msg);
            if (S.platform.message)
               S.platform.message(S.platform.ctx, m->msg, m->frames * 1000u / 60u);
         }
         return true;
      }

      case RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION:
         if (!data) return false;
         *(unsigned*)data = 1;
         return true;

      case RETRO_ENVIRONMENT_SET_MESSAGE_EXT:
      {
         const struct retro_message_ext *m = (const struct retro_message_ext*)data;
         if (m && m->msg)
         {
            astra_log(m->level == RETRO_LOG_ERROR ? RETRO_LOG_ERROR : RETRO_LOG_INFO,
                  "Message : %s", m->msg);
            if (S.platform.message && m->target != RETRO_MESSAGE_TARGET_LOG)
               S.platform.message(S.platform.ctx, m->msg, m->duration);
         }
         return true;
      }

      case RETRO_ENVIRONMENT_SHUTDOWN:
         S.shutdown = true;
         astra_log(RETRO_LOG_WARN, "Arrêt demandé par le moteur");
         return true;

      case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
      case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
      case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
      case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
      case RETRO_ENVIRONMENT_SET_SUBSYSTEM_INFO:
      case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK:
      case RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE:
      case RETRO_ENVIRONMENT_SET_MINIMUM_AUDIO_LATENCY:
      case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
      case RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT:
         return true;

      case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
         if (data)
            S.quirks = *(const uint64_t*)data;
         return true;

      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY:
         if (!data) return false;
         *(const char**)data = S.system_dir;
         return S.system_dir[0] != '\0';

      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         if (!data) return false;
         *(const char**)data = S.save_dir;
         return S.save_dir[0] != '\0';

      case RETRO_ENVIRONMENT_GET_LIBRETRO_PATH:
         if (!data) return false;
         *(const char**)data = S.core_path;
         return true;

      case RETRO_ENVIRONMENT_GET_USERNAME:
         if (!data) return false;
         *(const char**)data = "Astra";
         return true;

      case RETRO_ENVIRONMENT_GET_LANGUAGE:
         if (!data) return false;
         *(unsigned*)data = S.language;
         return true;

      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
      {
         enum retro_pixel_format f;
         if (!data) return false;
         f = *(const enum retro_pixel_format*)data;
         if (f != RETRO_PIXEL_FORMAT_0RGB1555 && f != RETRO_PIXEL_FORMAT_XRGB8888 &&
               f != RETRO_PIXEL_FORMAT_RGB565)
            return false;
         S.pixel_format = f;
         return true;
      }

      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         if (!data) return false;
         ((struct retro_log_callback*)data)->log = core_log;
         return true;

      case RETRO_ENVIRONMENT_GET_PERF_INTERFACE:
      {
         struct retro_perf_callback *p = (struct retro_perf_callback*)data;
         if (!p) return false;
         p->get_time_usec    = perf_time_usec;
         p->get_cpu_features = perf_cpu_features;
         p->get_perf_counter = perf_counter;
         p->perf_register    = perf_register;
         p->perf_start       = perf_start;
         p->perf_stop        = perf_stop;
         p->perf_log         = perf_log;
         return true;
      }

      case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
         if (!data) return false;
         ((struct retro_rumble_interface*)data)->set_rumble_state = rumble_set;
         return true;

      case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
         return true;

      case RETRO_ENVIRONMENT_GET_INPUT_DEVICE_CAPABILITIES:
         if (!data) return false;
         *(uint64_t*)data = (1 << RETRO_DEVICE_JOYPAD) | (1 << RETRO_DEVICE_ANALOG) |
               (1 << RETRO_DEVICE_POINTER);
         return true;

      case RETRO_ENVIRONMENT_GET_INPUT_MAX_USERS:
         if (!data) return false;
         *(unsigned*)data = 1;
         return true;

      case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
         if (!data) return false;
         *(int*)data = 1 | 2;
         return true;

      case RETRO_ENVIRONMENT_GET_FASTFORWARDING:
         if (!data) return false;
         *(bool*)data = false;
         return true;

      case RETRO_ENVIRONMENT_GET_TARGET_REFRESH_RATE:
         if (!data) return false;
         *(float*)data = 60.0f;
         return true;

      case RETRO_ENVIRONMENT_GET_THROTTLE_STATE:
      {
         struct retro_throttle_state *t = (struct retro_throttle_state*)data;
         if (!t) return false;
         t->mode = RETRO_THROTTLE_NONE;
         t->rate = (float)(S.av.timing.fps > 0 ? S.av.timing.fps : 60.0);
         return true;
      }

      case RETRO_ENVIRONMENT_SET_FRAME_TIME_CALLBACK:
         if (!data) return false;
         S.frame_time = *(const struct retro_frame_time_callback*)data;
         return true;

      /* ---- Options ---- */
      case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
         if (!data) return false;
         *(unsigned*)data = 2;
         return true;

      case RETRO_ENVIRONMENT_SET_VARIABLES:
         declare_legacy((const struct retro_variable*)data);
         return true;

      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS:
         declare_v1((const struct retro_core_option_definition*)data);
         return true;

      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL:
      {
         const struct retro_core_options_intl *intl = (const struct retro_core_options_intl*)data;
         if (!intl) return false;
         declare_v1(intl->us);
         return true;
      }

      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
         declare_v2((const struct retro_core_options_v2*)data);
         return true;

      case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
      {
         const struct retro_core_options_v2_intl *intl = (const struct retro_core_options_v2_intl*)data;
         if (!intl) return false;
         declare_v2(intl->us);
         return true;
      }

      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *v = (struct retro_variable*)data;
         option_entry *e;
         if (!v || !v->key) return false;
         e = find_option(v->key);
         if (e)
         {
            v->value = e->value;
            return true;
         }
         v->value = override_for(v->key);
         return v->value != NULL;
      }

      case RETRO_ENVIRONMENT_SET_VARIABLE:
      {
         const struct retro_variable *v = (const struct retro_variable*)data;
         if (!v)
            return true; /* sonde de prise en charge */
         return v->key && v->value && astra_core_set_option(v->key, v->value);
      }

      case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
         if (!data) return false;
         *(bool*)data = S.options_dirty;
         S.options_dirty = false;
         return true;

      /* ---- Géométrie et cadence ---- */
      case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
         if (!data) return false;
         S.av = *(const struct retro_system_av_info*)data;
         astra_log(RETRO_LOG_INFO, "Nouvelle cadence : %.3f i/s, %.0f Hz, %ux%u",
               S.av.timing.fps, S.av.timing.sample_rate,
               S.av.geometry.base_width, S.av.geometry.base_height);
         if (S.platform.av_info_changed)
            S.platform.av_info_changed(S.platform.ctx, &S.av);
         return true;

      case RETRO_ENVIRONMENT_SET_GEOMETRY:
      {
         const struct retro_game_geometry *g = (const struct retro_game_geometry*)data;
         if (!g) return false;
         S.av.geometry.base_width   = g->base_width;
         S.av.geometry.base_height  = g->base_height;
         S.av.geometry.aspect_ratio = g->aspect_ratio;
         if (g->max_width)  S.av.geometry.max_width  = g->max_width;
         if (g->max_height) S.av.geometry.max_height = g->max_height;
         return true;
      }

      /* ---- Rendu matériel ---- */
      case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
         if (!data || S.platform.preferred_hw == RETRO_HW_CONTEXT_NONE)
            return false;
         *(unsigned*)data = (unsigned)S.platform.preferred_hw;
         return true;

      case RETRO_ENVIRONMENT_SET_HW_RENDER:
      {
         struct retro_hw_render_callback *cb = (struct retro_hw_render_callback*)data;
         if (!cb || !S.platform.hw_render_request)
            return false;
         if (!S.platform.hw_render_request(S.platform.ctx, cb))
         {
            astra_log(RETRO_LOG_INFO, "Contexte matériel %u refusé", (unsigned)cb->context_type);
            return false;
         }
         S.hw = *cb;
         S.hw_requested = true;
         astra_log(RETRO_LOG_INFO, "Contexte matériel %u accepté", (unsigned)cb->context_type);
         return true;
      }

      case RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE:
      {
         const struct retro_hw_render_context_negotiation_interface *iface =
            (const struct retro_hw_render_context_negotiation_interface*)data;
         if (!iface || iface->interface_type != RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN)
            return false;
         if (S.platform.hw_negotiation)
            S.platform.hw_negotiation(S.platform.ctx, iface);
         return true;
      }

      case RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT:
      {
         struct retro_hw_render_context_negotiation_interface *iface =
            (struct retro_hw_render_context_negotiation_interface*)data;
         if (!iface || S.platform.preferred_hw != RETRO_HW_CONTEXT_VULKAN)
            return false;
         if (iface->interface_type == RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN)
         {
            iface->interface_version = 2;
            return true;
         }
         iface->interface_version = 0;
         return true;
      }

      case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
      {
         const struct retro_hw_render_interface *iface;
         if (!data || !S.platform.hw_interface)
            return false;
         iface = S.platform.hw_interface(S.platform.ctx);
         if (!iface)
            return false;
         *(const struct retro_hw_render_interface**)data = iface;
         return true;
      }

      /* ---- Recompilateurs (JIT) ---- */
      case RETRO_ENVIRONMENT_GET_JIT_CAPABLE:
         if (!data) return false;
         *(bool*)data = S.platform.jit_capable ? S.platform.jit_capable(S.platform.ctx) : false;
         return true;

      case RETRO_ENVIRONMENT_EXEC_MEM_ALLOC:
      {
         struct retro_exec_mem_alloc *a = (struct retro_exec_mem_alloc*)data;
         if (!a || a->version < 1 || !S.platform.exec_mem_alloc)
            return false;
         if (!S.platform.exec_mem_alloc(S.platform.ctx, a))
         {
            a->mode = RETRO_EXEC_MEM_MODE_UNAVAILABLE;
            a->rx   = NULL;
            a->rw   = NULL;
         }
         return true;
      }

      case RETRO_ENVIRONMENT_EXEC_MEM_FREE:
         if (!data || !S.platform.exec_mem_free)
            return false;
         return S.platform.exec_mem_free(S.platform.ctx, (struct retro_exec_mem_free*)data);

      default:
         return false;
   }
}

/* ------------------------------------------------------------------------ */
/* Vidéo, audio, entrées                                                      */

void astra_convert_to_bgra(uint32_t *dst, const void *src, unsigned width, unsigned height,
      size_t pitch, enum retro_pixel_format format)
{
   unsigned x, y;
   for (y = 0; y < height; y++)
   {
      const uint8_t *row = (const uint8_t*)src + (size_t)y * pitch;
      uint32_t *out      = dst + (size_t)y * width;
      switch (format)
      {
         case RETRO_PIXEL_FORMAT_XRGB8888:
         {
            const uint32_t *in = (const uint32_t*)row;
            for (x = 0; x < width; x++)
               out[x] = in[x] | 0xff000000u;
            break;
         }
         case RETRO_PIXEL_FORMAT_RGB565:
         {
            const uint16_t *in = (const uint16_t*)row;
            for (x = 0; x < width; x++)
            {
               uint16_t p = in[x];
               uint32_t r = (p >> 11) & 0x1f, g = (p >> 5) & 0x3f, b = p & 0x1f;
               r = (r << 3) | (r >> 2);
               g = (g << 2) | (g >> 4);
               b = (b << 3) | (b >> 2);
               out[x] = 0xff000000u | (r << 16) | (g << 8) | b;
            }
            break;
         }
         default: /* 0RGB1555 */
         {
            const uint16_t *in = (const uint16_t*)row;
            for (x = 0; x < width; x++)
            {
               uint16_t p = in[x];
               uint32_t r = (p >> 10) & 0x1f, g = (p >> 5) & 0x1f, b = p & 0x1f;
               r = (r << 3) | (r >> 2);
               g = (g << 3) | (g >> 2);
               b = (b << 3) | (b >> 2);
               out[x] = 0xff000000u | (r << 16) | (g << 8) | b;
            }
            break;
         }
      }
   }
}

static void RETRO_CALLCONV video_refresh(const void *data, unsigned width, unsigned height, size_t pitch)
{
   if (data == RETRO_HW_FRAME_BUFFER_VALID)
   {
      S.frames_video++;
      if (S.platform.video_hw)
         S.platform.video_hw(S.platform.ctx, width, height);
      return;
   }
   if (!data || !width || !height)
   {
      if (S.platform.video_dupe)
         S.platform.video_dupe(S.platform.ctx);
      return;
   }
   {
      size_t needed = (size_t)width * height;
      if (needed > S.bgra_capacity)
      {
         uint32_t *grown = (uint32_t*)realloc(S.bgra, needed * sizeof(uint32_t));
         if (!grown)
            return;
         S.bgra = grown;
         S.bgra_capacity = needed;
      }
   }
   astra_convert_to_bgra(S.bgra, data, width, height, pitch, S.pixel_format);
   S.frames_video++;
   if (S.platform.video_sw)
      S.platform.video_sw(S.platform.ctx, S.bgra, width, height);
}

static void RETRO_CALLCONV audio_sample(int16_t left, int16_t right)
{
   int16_t frame[2] = { left, right };
   astra_audio_write(frame, 1);
}

static size_t RETRO_CALLCONV audio_batch(const int16_t *data, size_t frames)
{
   astra_audio_write(data, frames);
   return frames;
}

static void RETRO_CALLCONV input_poll(void)
{
}

static int16_t unpack_x(int32_t v) { return (int16_t)(v & 0xffff); }
static int16_t unpack_y(int32_t v) { return (int16_t)((uint32_t)v >> 16); }
static int32_t pack_xy(int16_t x, int16_t y) { return (int32_t)((uint32_t)(uint16_t)x | ((uint32_t)(uint16_t)y << 16)); }

static int16_t RETRO_CALLCONV input_state(unsigned port, unsigned device, unsigned index, unsigned id)
{
   uint32_t buttons;
   if (port != 0)
      return 0;
   buttons = atomic_load_explicit(&in_buttons, memory_order_relaxed);
   switch (device & RETRO_DEVICE_MASK)
   {
      case RETRO_DEVICE_JOYPAD:
         if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
            return (int16_t)(buttons & 0xffff);
         return id < 16 && (buttons & (1u << id)) ? 1 : 0;
      case RETRO_DEVICE_ANALOG:
         if (index == RETRO_DEVICE_INDEX_ANALOG_BUTTON)
            return id < 16 && (buttons & (1u << id)) ? 0x7fff : 0;
         if (index <= RETRO_DEVICE_INDEX_ANALOG_RIGHT)
         {
            int32_t v = atomic_load_explicit(&in_analog[index], memory_order_relaxed);
            return id == RETRO_DEVICE_ID_ANALOG_X ? unpack_x(v) : unpack_y(v);
         }
         return 0;
      case RETRO_DEVICE_POINTER:
      {
         bool pressed = atomic_load_explicit(&in_pointer_pressed, memory_order_relaxed);
         int32_t v    = atomic_load_explicit(&in_pointer, memory_order_relaxed);
         if (index != 0)
            return 0;
         switch (id)
         {
            case RETRO_DEVICE_ID_POINTER_X:       return pressed ? unpack_x(v) : 0;
            case RETRO_DEVICE_ID_POINTER_Y:       return pressed ? unpack_y(v) : 0;
            case RETRO_DEVICE_ID_POINTER_PRESSED: return pressed ? 1 : 0;
            case RETRO_DEVICE_ID_POINTER_COUNT:   return pressed ? 1 : 0;
            default: return 0;
         }
      }
      default:
         return 0;
   }
}

void astra_input_set_buttons(uint32_t mask)
{
   atomic_store(&in_buttons, mask);
}

void astra_input_press(unsigned id, bool pressed)
{
   if (id >= 16)
      return;
   if (pressed)
      atomic_fetch_or(&in_buttons, 1u << id);
   else
      atomic_fetch_and(&in_buttons, ~(1u << id));
}

uint32_t astra_input_buttons(void)
{
   return atomic_load(&in_buttons);
}

void astra_input_set_analog(unsigned index, int16_t x, int16_t y)
{
   if (index < 2)
      atomic_store(&in_analog[index], pack_xy(x, y));
}

void astra_input_set_pointer(int16_t x, int16_t y, bool pressed)
{
   atomic_store(&in_pointer, pack_xy(x, y));
   atomic_store(&in_pointer_pressed, pressed);
}

void astra_input_release_all(void)
{
   atomic_store(&in_buttons, 0);
   atomic_store(&in_analog[0], 0);
   atomic_store(&in_analog[1], 0);
   atomic_store(&in_pointer_pressed, false);
}

/* ------------------------------------------------------------------------ */
/* Chargement                                                                 */

static void fail(char *err, size_t err_len, const char *fmt, ...)
{
   va_list ap;
   if (!err || !err_len)
      return;
   va_start(ap, fmt);
   vsnprintf(err, err_len, fmt, ap);
   va_end(ap);
   astra_log(RETRO_LOG_ERROR, "%s", err);
}

#define LOAD_SYM(name) do { \
   *(void**)&S.sym.name = dlsym(S.handle, #name); \
   if (!S.sym.name) { fail(err, err_len, "Moteur incomplet : %s absent", #name); goto error; } \
} while (0)

static bool read_file(const char *path, void **data, size_t *size)
{
   FILE *f = fopen(path, "rb");
   long len;
   void *buf;
   if (!f)
      return false;
   if (fseek(f, 0, SEEK_END) != 0 || (len = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0)
   {
      fclose(f);
      return false;
   }
   buf = malloc(len > 0 ? (size_t)len : 1);
   if (!buf)
   {
      fclose(f);
      return false;
   }
   if (len > 0 && fread(buf, 1, (size_t)len, f) != (size_t)len)
   {
      free(buf);
      fclose(f);
      return false;
   }
   fclose(f);
   *data = buf;
   *size = (size_t)len;
   return true;
}

static bool write_file_atomic(const char *path, const void *data, size_t size)
{
   char tmp[1100];
   FILE *f;
   snprintf(tmp, sizeof(tmp), "%s.tmp", path);
   f = fopen(tmp, "wb");
   if (!f)
      return false;
   if (size && fwrite(data, 1, size, f) != size)
   {
      fclose(f);
      unlink(tmp);
      return false;
   }
   if (fflush(f) != 0 || fsync(fileno(f)) != 0)
   {
      fclose(f);
      unlink(tmp);
      return false;
   }
   fclose(f);
   if (rename(tmp, path) != 0)
   {
      unlink(tmp);
      return false;
   }
   return true;
}

bool astra_core_load(const astra_load_params *params, const astra_platform *platform,
      char *err, size_t err_len)
{
   struct retro_game_info game;
   if (err && err_len)
      err[0] = '\0';
   if (S.loaded)
      astra_core_unload();

   {
      /* Conserver le tampon d'image et les journaux en mémoire entre parties. */
      uint32_t *bgra = S.bgra;
      size_t cap     = S.bgra_capacity;
      memset(&S, 0, sizeof(S));
      S.bgra          = bgra;
      S.bgra_capacity = cap;
   }
   S.pixel_format = RETRO_PIXEL_FORMAT_0RGB1555;
   S.language     = params->language ? params->language : RETRO_LANGUAGE_FRENCH;
   if (platform)
      S.platform = *platform;
   snprintf(S.system_dir, sizeof(S.system_dir), "%s", params->system_dir ? params->system_dir : "");
   snprintf(S.save_dir, sizeof(S.save_dir), "%s", params->save_dir ? params->save_dir : "");
   snprintf(S.core_path, sizeof(S.core_path), "%s", params->core_path ? params->core_path : "");
   snprintf(S.rom_path, sizeof(S.rom_path), "%s", params->rom_path ? params->rom_path : "");
   if (params->log_path)
      S.log_file = fopen(params->log_path, "w");
   astra_input_release_all();

   S.handle = dlopen(S.core_path, RTLD_NOW | RTLD_LOCAL);
   if (!S.handle)
   {
      const char *why = dlerror();
      fail(err, err_len, "Impossible de charger le moteur : %s", why ? why : "inconnu");
      goto error;
   }

   LOAD_SYM(retro_init);
   LOAD_SYM(retro_deinit);
   LOAD_SYM(retro_api_version);
   LOAD_SYM(retro_get_system_info);
   LOAD_SYM(retro_get_system_av_info);
   LOAD_SYM(retro_set_environment);
   LOAD_SYM(retro_set_video_refresh);
   LOAD_SYM(retro_set_audio_sample);
   LOAD_SYM(retro_set_audio_sample_batch);
   LOAD_SYM(retro_set_input_poll);
   LOAD_SYM(retro_set_input_state);
   LOAD_SYM(retro_set_controller_port_device);
   LOAD_SYM(retro_reset);
   LOAD_SYM(retro_run);
   LOAD_SYM(retro_serialize_size);
   LOAD_SYM(retro_serialize);
   LOAD_SYM(retro_unserialize);
   LOAD_SYM(retro_load_game);
   LOAD_SYM(retro_unload_game);
   LOAD_SYM(retro_get_memory_data);
   LOAD_SYM(retro_get_memory_size);

   if (S.sym.retro_api_version() != RETRO_API_VERSION)
   {
      fail(err, err_len, "Version d'API libretro inattendue : %u", S.sym.retro_api_version());
      goto error;
   }

   S.sym.retro_set_environment(environment);
   S.sym.retro_set_video_refresh(video_refresh);
   S.sym.retro_set_audio_sample(audio_sample);
   S.sym.retro_set_audio_sample_batch(audio_batch);
   S.sym.retro_set_input_poll(input_poll);
   S.sym.retro_set_input_state(input_state);
   S.sym.retro_init();
   S.loaded = true;

   S.sym.retro_get_system_info(&S.info);
   astra_log(RETRO_LOG_INFO, "Moteur : %s %s (chemin complet : %s)",
         S.info.library_name ? S.info.library_name : "?",
         S.info.library_version ? S.info.library_version : "?",
         S.info.need_fullpath ? "oui" : "non");

   memset(&game, 0, sizeof(game));
   game.path = S.rom_path;
   if (!S.info.need_fullpath)
   {
      if (!read_file(S.rom_path, &S.rom_data, &S.rom_size))
      {
         fail(err, err_len, "Lecture du jeu impossible (%s)", strerror(errno));
         goto error;
      }
      game.data = S.rom_data;
      game.size = S.rom_size;
   }

   if (!S.sym.retro_load_game(&game))
   {
      fail(err, err_len, "Le moteur a refusé ce fichier de jeu.");
      goto error;
   }
   S.game_loaded = true;
   S.sym.retro_get_system_av_info(&S.av);
   astra_log(RETRO_LOG_INFO, "Jeu chargé : %ux%u, %.3f i/s, %.0f Hz",
         S.av.geometry.base_width, S.av.geometry.base_height,
         S.av.timing.fps, S.av.timing.sample_rate);
   S.sym.retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
   return true;

error:
   astra_core_unload();
   return false;
}

void astra_core_hw_context_reset(void)
{
   if (!S.game_loaded || !S.hw_requested || S.hw_reset_done)
      return;
   S.hw_reset_done = true;
   if (S.hw.context_reset)
      S.hw.context_reset();
}

bool astra_core_uses_hw(void)
{
   return S.hw_requested;
}

const struct retro_hw_render_callback *astra_core_hw_callback(void)
{
   return S.hw_requested ? &S.hw : NULL;
}

bool astra_core_set_controller(unsigned port, unsigned device)
{
   if (!S.game_loaded)
      return false;
   S.sym.retro_set_controller_port_device(port, device);
   return true;
}

void astra_core_run_frame(void)
{
   if (!S.game_loaded || S.shutdown)
      return;
   if (S.frame_time.callback)
   {
      retro_usec_t usec = S.frame_time.reference;
      if (S.av.timing.fps > 0)
         usec = (retro_usec_t)(1000000.0 / S.av.timing.fps);
      S.frame_time.callback(usec);
   }
   S.sym.retro_run();
   S.frames_run++;
}

void astra_core_reset(void)
{
   if (S.game_loaded)
      S.sym.retro_reset();
}

void astra_core_unload(void)
{
   if (S.game_loaded)
   {
      if (S.hw_requested && S.hw_reset_done && S.hw.context_destroy)
         S.hw.context_destroy();
      S.sym.retro_unload_game();
      S.game_loaded = false;
   }
   if (S.loaded)
   {
      S.sym.retro_deinit();
      S.loaded = false;
   }
   if (S.handle)
   {
      dlclose(S.handle);
      S.handle = NULL;
   }
   free(S.rom_data);
   S.rom_data = NULL;
   free(S.sram_snapshot);
   S.sram_snapshot = NULL;
   S.sram_snapshot_size = 0;
   free_options();
   if (S.log_file)
   {
      fclose(S.log_file);
      S.log_file = NULL;
   }
   memset(&S.sym, 0, sizeof(S.sym));
   S.hw_requested  = false;
   S.hw_reset_done = false;
}

bool astra_core_loaded(void)
{
   return S.game_loaded;
}

bool astra_core_shutdown_requested(void)
{
   return S.shutdown;
}

struct retro_system_av_info astra_core_av_info(void)
{
   return S.av;
}

const char *astra_core_library_name(void)
{
   return S.info.library_name ? S.info.library_name : "";
}

const char *astra_core_library_version(void)
{
   return S.info.library_version ? S.info.library_version : "";
}

uint64_t astra_core_frames_run(void)
{
   return S.frames_run;
}

uint64_t astra_core_frames_video(void)
{
   return S.frames_video;
}

/* ------------------------------------------------------------------------ */
/* États et sauvegardes                                                       */

size_t astra_core_state_size(void)
{
   return S.game_loaded ? S.sym.retro_serialize_size() : 0;
}

bool astra_core_save_state(const char *path)
{
   size_t size;
   void *buf;
   bool ok;
   if (!S.game_loaded || !path)
      return false;
   size = S.sym.retro_serialize_size();
   if (!size)
      return false;
   buf = malloc(size);
   if (!buf)
      return false;
   ok = S.sym.retro_serialize(buf, size) && write_file_atomic(path, buf, size);
   free(buf);
   astra_log(ok ? RETRO_LOG_INFO : RETRO_LOG_WARN, "État %s : %s (%zu octets)",
         ok ? "enregistré" : "non enregistré", path, size);
   return ok;
}

bool astra_core_load_state(const char *path)
{
   void *buf = NULL;
   size_t size = 0;
   bool ok;
   if (!S.game_loaded || !path)
      return false;
   if (!read_file(path, &buf, &size) || !size)
   {
      free(buf);
      return false;
   }
   ok = S.sym.retro_unserialize(buf, size);
   free(buf);
   astra_log(ok ? RETRO_LOG_INFO : RETRO_LOG_WARN, "État %s : %s",
         ok ? "restauré" : "refusé par le moteur", path);
   if (ok)
      S.sym.retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
   return ok;
}

bool astra_core_save_sram(const char *path, bool only_if_changed)
{
   void *data;
   size_t size;
   if (!S.game_loaded || !path)
      return false;
   data = S.sym.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
   size = S.sym.retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
   if (!data || !size)
      return false;
   if (only_if_changed && S.sram_snapshot && S.sram_snapshot_size == size &&
         !memcmp(S.sram_snapshot, data, size))
      return true;
   if (!write_file_atomic(path, data, size))
      return false;
   if (S.sram_snapshot_size != size)
   {
      free(S.sram_snapshot);
      S.sram_snapshot = (uint8_t*)malloc(size);
      S.sram_snapshot_size = S.sram_snapshot ? size : 0;
   }
   if (S.sram_snapshot)
      memcpy(S.sram_snapshot, data, size);
   return true;
}

bool astra_core_load_sram(const char *path)
{
   void *data, *file = NULL;
   size_t size, file_size = 0;
   if (!S.game_loaded || !path)
      return false;
   data = S.sym.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
   size = S.sym.retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
   if (!data || !size)
      return false;
   if (!read_file(path, &file, &file_size))
      return false;
   memcpy(data, file, file_size < size ? file_size : size);
   free(S.sram_snapshot);
   S.sram_snapshot = (uint8_t*)malloc(size);
   S.sram_snapshot_size = S.sram_snapshot ? size : 0;
   if (S.sram_snapshot)
      memcpy(S.sram_snapshot, data, size);
   free(file);
   astra_log(RETRO_LOG_INFO, "Sauvegarde de cartouche chargée (%zu octets)", file_size);
   return true;
}
