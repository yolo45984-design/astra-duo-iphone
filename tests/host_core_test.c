/*
 * Essai hôte du frontal libretro d'Astra Duo iPhone.
 * Charge un vrai moteur libretro compilé pour Linux (mGBA) avec les ROM
 * homebrew du projet, et vérifie image, son, entrées, options, états,
 * sauvegarde de cartouche et cycles chargement / déchargement.
 *
 * Usage : host_core_test <moteur.so> <rom.gba> <rom.gb> <dossier temporaire>
 */
#include "../AstraDuo/Core/astra_core.h"
#include "../AstraDuo/Core/astra_audio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int failures, assertions;
#define CHECK(cond, ...) do { assertions++; if (!(cond)) { failures++; printf("ÉCHEC %s:%d : ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static unsigned sw_frames, last_w, last_h, dupes;
static uint64_t last_hash;
static unsigned av_changes;

static void on_video_sw(void *ctx, const uint32_t *bgra, unsigned w, unsigned h)
{
   uint64_t hsh = 1469598103934665603ull;
   size_t i;
   (void)ctx;
   sw_frames++;
   last_w = w;
   last_h = h;
   for (i = 0; i < (size_t)w * h; i++)
   {
      hsh ^= bgra[i];
      hsh *= 1099511628211ull;
      if ((bgra[i] >> 24) != 0xff)
      {
         printf("alpha invalide\n");
         break;
      }
   }
   last_hash = hsh;
}

static void on_dupe(void *ctx) { (void)ctx; dupes++; }
static void on_av(void *ctx, const struct retro_system_av_info *i) { (void)ctx; (void)i; av_changes++; }
static bool refuse_hw(void *ctx, const struct retro_hw_render_callback *cb) { (void)ctx; (void)cb; return false; }

static astra_platform platform(void)
{
   astra_platform p;
   memset(&p, 0, sizeof(p));
   p.video_sw          = on_video_sw;
   p.video_dupe        = on_dupe;
   p.hw_render_request = refuse_hw;
   p.av_info_changed   = on_av;
   p.preferred_hw      = RETRO_HW_CONTEXT_NONE;
   return p;
}

static void test_conversions(void)
{
   uint16_t px565[2] = { 0xF800, 0x07E0 };
   uint16_t px1555[2] = { 0x7C00, 0x001F };
   uint32_t px8888[2] = { 0x00112233, 0x00ABCDEF };
   uint32_t out[2];
   astra_convert_to_bgra(out, px565, 2, 1, 4, RETRO_PIXEL_FORMAT_RGB565);
   CHECK(out[0] == 0xFFFF0000u && out[1] == 0xFF00FF00u, "RGB565 → %08x %08x", out[0], out[1]);
   astra_convert_to_bgra(out, px1555, 2, 1, 4, RETRO_PIXEL_FORMAT_0RGB1555);
   CHECK(out[0] == 0xFFFF0000u && out[1] == 0xFF0000FFu, "0RGB1555 → %08x %08x", out[0], out[1]);
   astra_convert_to_bgra(out, px8888, 2, 1, 8, RETRO_PIXEL_FORMAT_XRGB8888);
   CHECK(out[0] == 0xFF112233u && out[1] == 0xFFABCDEFu, "XRGB8888 → %08x %08x", out[0], out[1]);
}

static void test_audio_ring(void)
{
   int16_t in[8] = { 100, -100, 200, -200, 32767, -32768, 0, 1 };
   float l[6], r[6];
   CHECK(astra_audio_init(3), "init");
   CHECK(astra_audio_capacity() == 4, "capacité arrondie %zu", astra_audio_capacity());
   CHECK(astra_audio_write(in, 4) == 4, "écriture");
   CHECK(astra_audio_write(in, 1) == 0, "anneau plein");
   CHECK(astra_audio_dropped() == 1, "compteur de pertes");
   CHECK(astra_audio_read_float(l, r, 6, 1.0f) == 4, "lecture");
   CHECK(l[0] > 0.0030f && l[0] < 0.0031f && r[0] < 0.0f, "valeurs %f %f", l[0], r[0]);
   CHECK(l[2] > 0.999f && r[2] == -1.0f, "extrêmes %f %f", l[2], r[2]);
   CHECK(l[4] == 0.0f && l[5] == 0.0f, "silence en cas de manque");
   CHECK(astra_audio_underruns() == 2, "compteur de manques %llu", (unsigned long long)astra_audio_underruns());
   astra_audio_write(in, 2);
   astra_audio_clear();
   CHECK(astra_audio_queued() == 0, "vidage");
   CHECK(astra_audio_init(48000), "réinit");

   /* Rééchantillonnage 32768 Hz → 48000 Hz d'une sinusoïde, contrôle du débit. */
   {
      static int16_t sine[32768 * 2];
      static float ol[48000], or_[48000];
      size_t k, produced = 0, nonzero = 0;
      float peak = 0.0f;
      for (k = 0; k < 32768; k++)
      {
         int16_t v = (int16_t)(16000.0 * __builtin_sin(2.0 * 3.14159265358979 * 440.0 * (double)k / 32768.0));
         sine[k * 2] = v;
         sine[k * 2 + 1] = (int16_t)-v;
      }
      astra_audio_init(65536);
      astra_audio_reset_resampler();
      astra_audio_write(sine, 32768);
      astra_audio_read_resampled(ol, or_, 48000, 32768.0, 48000.0, 16384, 0.005, 1.0f);
      for (k = 0; k < 48000; k++)
      {
         if (ol[k] != 0.0f) nonzero++;
         if (ol[k] > peak) peak = ol[k];
         if (ol[k] + or_[k] > 0.0001f || ol[k] + or_[k] < -0.0001f) { produced = 9999999; break; }
      }
      CHECK(produced == 0, "canaux droit et gauche cohérents");
      CHECK(nonzero > 47000, "sortie continue (%zu valeurs non nulles)", nonzero);
      CHECK(peak > 0.45f && peak < 0.5f, "amplitude conservée %f", peak);
      CHECK(astra_audio_queued() < 600, "anneau consommé au bon rythme (%zu restant)", astra_audio_queued());
   }
}

static int run_game(const char *core, const char *rom, const char *dir, unsigned expect_w, unsigned expect_h, int cycle)
{
   char err[512], save_dir[600], sys_dir[600], state[700], sram[700], logp[700], buf[4096];
   astra_load_params params;
   astra_platform p = platform();
   uint64_t before_hash, after_load_hash;
   unsigned i;
   size_t queued;

   snprintf(save_dir, sizeof(save_dir), "%s/saves", dir);
   snprintf(sys_dir, sizeof(sys_dir), "%s/system", dir);
   mkdir(save_dir, 0755);
   mkdir(sys_dir, 0755);
   snprintf(state, sizeof(state), "%s/quick.state", save_dir);
   snprintf(sram, sizeof(sram), "%s/battery.srm", save_dir);
   snprintf(logp, sizeof(logp), "%s/session.log", dir);

   memset(&params, 0, sizeof(params));
   params.core_path  = core;
   params.rom_path   = rom;
   params.system_dir = sys_dir;
   params.save_dir   = save_dir;
   params.log_path   = logp;

   astra_core_clear_overrides();
   astra_core_set_override("mgba_skip_bios", "ON");
   astra_core_set_override("mgba_sgb_borders", "OFF");
   astra_core_set_override("mgba_gb_model", "Valeur inexistante");

   sw_frames = dupes = 0;
   astra_audio_init(65536);
   CHECK(astra_core_load(&params, &p, err, sizeof(err)), "chargement %s : %s", rom, err);
   if (!astra_core_loaded())
      return 1;
   {
      struct retro_system_av_info av = astra_core_av_info();
      CHECK(av.timing.fps > 50 && av.timing.fps < 70, "cadence %f", av.timing.fps);
      CHECK(av.timing.sample_rate >= 22050, "fréquence %f", av.timing.sample_rate);
      CHECK(av.geometry.base_width == expect_w && av.geometry.base_height == expect_h,
            "géométrie %ux%u", av.geometry.base_width, av.geometry.base_height);
   }
   CHECK(strstr(astra_core_library_name(), "mGBA") != NULL, "nom du moteur %s", astra_core_library_name());
   {
      const char *skip = astra_core_get_option("mgba_skip_bios");
      const char *model = astra_core_get_option("mgba_gb_model");
      CHECK(skip && !strcmp(skip, "ON"), "option imposée mgba_skip_bios=%s", skip ? skip : "(nulle)");
      CHECK(model && strcmp(model, "Valeur inexistante") != 0, "valeur refusée remplacée par le défaut (%s)", model ? model : "(nulle)");
   }

   for (i = 0; i < 180; i++)
      astra_core_run_frame();
   CHECK(sw_frames + dupes >= 170, "images reçues %u (+%u répétées)", sw_frames, dupes);
   CHECK(last_w == expect_w && last_h == expect_h, "taille d'image %ux%u", last_w, last_h);
   queued = astra_audio_queued() + (size_t)astra_audio_dropped();
   {
      struct retro_system_av_info av = astra_core_av_info();
      double expected = av.timing.sample_rate * 180.0 / av.timing.fps;
      CHECK(queued > expected * 0.8 && queued < expected * 1.2, "son : %zu trames pour %.0f attendues", queued, expected);
   }

   /* Entrées : les boutons atteignent le moteur sans erreur, puis relâchement. */
   astra_input_press(RETRO_DEVICE_ID_JOYPAD_A, true);
   astra_input_press(RETRO_DEVICE_ID_JOYPAD_START, true);
   CHECK(astra_input_buttons() == ((1u << RETRO_DEVICE_ID_JOYPAD_A) | (1u << RETRO_DEVICE_ID_JOYPAD_START)), "masque boutons");
   for (i = 0; i < 10; i++)
      astra_core_run_frame();
   astra_input_release_all();
   CHECK(astra_input_buttons() == 0, "relâchement");

   /* État : enregistrer, avancer, restaurer, rejouer la même séquence → même image. */
   CHECK(astra_core_state_size() > 0, "taille d'état");
   CHECK(astra_core_save_state(state), "enregistrement d'état");
   for (i = 0; i < 30; i++)
      astra_core_run_frame();
   before_hash = last_hash;
   CHECK(astra_core_load_state(state), "restauration d'état");
   for (i = 0; i < 30; i++)
      astra_core_run_frame();
   after_load_hash = last_hash;
   CHECK(before_hash == after_load_hash, "rejeu déterministe après restauration");
   {
      char missing[700];
      snprintf(missing, sizeof(missing), "%s/absent.state", save_dir);
      CHECK(!astra_core_load_state(missing), "fichier d'état absent refusé");
   }

   /* Options pendant la partie. */
   CHECK(astra_core_set_option("mgba_skip_bios", "OFF"), "changement d'option");
   CHECK(!strcmp(astra_core_get_option("mgba_skip_bios"), "OFF"), "option relue");
   astra_core_run_frame();

   /* Sauvegarde de cartouche (si le jeu en déclare une). */
   {
      bool has = astra_core_save_sram(sram, false);
      if (has)
      {
         CHECK(astra_core_save_sram(sram, true), "sauvegarde inchangée ignorée sans erreur");
         CHECK(astra_core_load_sram(sram), "relecture de la sauvegarde");
      }
      printf("  %s : SRAM %s\n", rom, has ? "présente" : "absente (homebrew sans sauvegarde)");
   }

   astra_core_reset();
   astra_core_run_frame();
   astra_core_last_log(buf, sizeof(buf));
   astra_core_unload();
   CHECK(!astra_core_loaded(), "déchargement (cycle %d)", cycle);
   {
      struct stat st;
      CHECK(stat(logp, &st) == 0 && st.st_size > 0, "journal de session écrit");
   }
   return 0;
}

int main(int argc, char **argv)
{
   int cycle;
   if (argc < 5)
   {
      fprintf(stderr, "usage: %s core.so rom.gba rom.gb dir\n", argv[0]);
      return 2;
   }
   test_conversions();
   test_audio_ring();
   for (cycle = 0; cycle < 2; cycle++)
   {
      run_game(argv[1], argv[2], argv[4], 240, 160, cycle);
      run_game(argv[1], argv[3], argv[4], 160, 144, cycle);
   }
   {
      char err[256];
      astra_load_params params;
      astra_platform p = platform();
      memset(&params, 0, sizeof(params));
      params.core_path = "/chemin/inexistant.so";
      params.rom_path  = argv[2];
      CHECK(!astra_core_load(&params, &p, err, sizeof(err)) && strstr(err, "moteur"), "moteur absent signalé : %s", err);
      params.core_path = argv[1];
      params.rom_path  = "/chemin/jeu-absent.gba";
      CHECK(!astra_core_load(&params, &p, err, sizeof(err)), "jeu absent signalé : %s", err);
      CHECK(!astra_core_loaded(), "état propre après échec");
   }
   printf("Frontal libretro : %d assertions, %d échec(s)\n", assertions, failures);
   return failures ? 1 : 0;
}
