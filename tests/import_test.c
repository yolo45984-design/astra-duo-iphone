/*
 * Essai hôte de la reconnaissance des jeux et de l'extraction ZIP
 * (Deflate, stocké, ZIP64, chemins dangereux, CRC, archive tronquée, LZMA).
 * Usage : import_test <dossier fixtures> <dossier temporaire>
 */
#include "../AstraDuo/Core/astra_detect.h"
#include "../AstraDuo/Core/astra_zip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, assertions;
#define CHECK(cond, ...) do { assertions++; if (!(cond)) { failures++; printf("ÉCHEC %s:%d : ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *F, *T;

static size_t load(const char *name, unsigned char **out)
{
   char path[1024];
   FILE *f;
   long n;
   snprintf(path, sizeof(path), "%s/%s", F, name);
   f = fopen(path, "rb");
   if (!f) { *out = NULL; return 0; }
   fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
   *out = malloc((size_t)n + 1);
   if (fread(*out, 1, (size_t)n, f) != (size_t)n) n = 0;
   fclose(f);
   return (size_t)n;
}

static astra_kind detect_file(const char *name, const char *ext)
{
   unsigned char *b;
   size_t n = load(name, &b);
   astra_kind k = astra_detect(b, n < ASTRA_DETECT_HEADER ? n : ASTRA_DETECT_HEADER, ext);
   free(b);
   return k;
}

static int find_entry(astra_zip_entry *e, size_t n, const char *name)
{
   size_t i;
   for (i = 0; i < n; i++)
      if (!strcmp(e[i].name, name))
         return (int)i;
   return -1;
}

static void test_detection(void)
{
   unsigned char *b;
   size_t n;
   CHECK(detect_file("test.gb", "gb") == ASTRA_KIND_GB, "test.gb");
   CHECK(detect_file("test.gbc", "gbc") == ASTRA_KIND_GBC, "test.gbc");
   CHECK(detect_file("test.gba", "gba") == ASTRA_KIND_GBA, "test.gba");
   CHECK(detect_file("test.nds", "nds") == ASTRA_KIND_DS, "test.nds");
   CHECK(detect_file("test.gba", "bin") == ASTRA_KIND_GBA, "contenu reconnu malgré l'extension");
   CHECK(detect_file("test-games.7z", "7z") == ASTRA_KIND_7Z, "7z");
   CHECK(detect_file("games-deflate.zip", "zip") == ASTRA_KIND_ZIP, "zip");
   CHECK(detect_file("page.html", "gba") == ASTRA_KIND_HTML, "page web déguisée");
   CHECK(!strcmp(astra_kind_system(ASTRA_KIND_GBC), "gbc"), "console gbc");
   CHECK(astra_kind_system(ASTRA_KIND_ZIP) == NULL, "pas de console pour un zip");
   CHECK(astra_kind_refusal(ASTRA_KIND_7Z, "7z") != NULL, "7z refusé avec explication");
   CHECK(astra_kind_refusal(ASTRA_KIND_WII, "iso") != NULL, "Wii refusée");
   CHECK(astra_kind_refusal(ASTRA_KIND_UNKNOWN, "dol") == NULL, ".dol accepté par l'extension");
   CHECK(astra_kind_refusal(ASTRA_KIND_UNKNOWN, "exe") != NULL, "format inconnu refusé");
   CHECK(!strcmp(astra_system_for_extension("rvz"), "gc") && !strcmp(astra_system_for_extension("3dsx"), "3ds"), "extensions");
   CHECK(astra_system_for_extension("nsp") == NULL && astra_system_for_extension("pkg") == NULL, "Switch / PS3 absents");

   n = load("test.dol", &b);
   CHECK(astra_dol_valid(b, n, n), "homebrew .dol valide");
   CHECK(!astra_dol_valid(b, n, n / 2), "homebrew .dol tronqué refusé");
   free(b);

   {
      /* En-têtes synthétiques : disque GameCube, Wii, NCSD 3DS avec code produit. */
      unsigned char h[0x400];
      char code[32], path[1024];
      FILE *f;
      memset(h, 0, sizeof(h));
      memcpy(h, "GMSE01", 6);
      h[0x1c] = 0xC2; h[0x1d] = 0x33; h[0x1e] = 0x9F; h[0x1f] = 0x3D;
      CHECK(astra_detect(h, sizeof(h), "iso") == ASTRA_KIND_GC_DISC, "disque GameCube");
      snprintf(path, sizeof(path), "%s/gc.iso", T);
      f = fopen(path, "wb"); fwrite(h, 1, sizeof(h), f); fclose(f);
      astra_rom_code(path, "gc", code, sizeof(code));
      CHECK(!strcmp(code, "GMSE"), "code GameCube %s", code);
      memset(h, 0, sizeof(h));
      h[0x18] = 0x5D; h[0x19] = 0x1C; h[0x1a] = 0x9E; h[0x1b] = 0xA3;
      CHECK(astra_detect(h, sizeof(h), "iso") == ASTRA_KIND_WII, "disque Wii");
      memset(h, 0, sizeof(h));
      memcpy(h + 0x100, "NCSD", 4);
      h[0x120] = 1; /* partition à 512 octets */
      memcpy(h + 0x200 + 0x100, "NCCH", 4);
      memcpy(h + 0x200 + 0x150, "CTR-P-ABCD", 10);
      CHECK(astra_detect(h, sizeof(h), "3ds") == ASTRA_KIND_3DS_CCI, "3DS NCSD");
      snprintf(path, sizeof(path), "%s/jeu.3ds", T);
      f = fopen(path, "wb"); fwrite(h, 1, sizeof(h), f); fclose(f);
      astra_rom_code(path, "3ds", code, sizeof(code));
      CHECK(!strcmp(code, "CTR-P-ABCD"), "code 3DS %s", code);
   }
   {
      char code[32], path[1024];
      snprintf(path, sizeof(path), "%s/test.nds", F);
      astra_rom_code(path, "ds", code, sizeof(code));
      printf("  code DS du homebrew : « %s »\n", code);
   }
}

static int same_file(const char *path, const char *fixture)
{
   unsigned char *a, *b;
   size_t na, nb;
   FILE *f = fopen(path, "rb");
   long n;
   int same;
   if (!f) return 0;
   fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
   a = malloc((size_t)n); na = fread(a, 1, (size_t)n, f); fclose(f);
   nb = load(fixture, &b);
   same = na == nb && !memcmp(a, b, na);
   free(a); free(b);
   return same;
}

static void test_zip(void)
{
   char path[1024], dest[1024], err[300];
   astra_zip_entry *e = NULL;
   size_t n = 0;
   int i;

   snprintf(path, sizeof(path), "%s/games-deflate.zip", F);
   CHECK(astra_zip_list(path, &e, &n, err, sizeof(err)), "liste deflate : %s", err);
   CHECK(find_entry(e, n, "../evasion.gb") < 0, "chemin hors du dossier ignoré");
   i = find_entry(e, n, "Dossier/Mon jeu GBA.gba");
   CHECK(i >= 0 && e[i].method == 8, "entrée deflate");
   if (i >= 0)
   {
      char base[256];
      astra_zip_safe_basename(e[i].name, base, sizeof(base));
      CHECK(!strcmp(base, "Mon jeu GBA.gba"), "nom de fichier final %s", base);
      snprintf(dest, sizeof(dest), "%s/%s", T, base);
      CHECK(astra_zip_extract(path, &e[i], dest, NULL, NULL, err, sizeof(err)), "extraction deflate : %s", err);
      CHECK(same_file(dest, "test.gba"), "octets identiques après extraction");
   }
   free(e);

   snprintf(path, sizeof(path), "%s/games-stored.zip", F);
   CHECK(astra_zip_list(path, &e, &n, err, sizeof(err)) && n == 1 && e[0].method == 0, "liste stocké");
   snprintf(dest, sizeof(dest), "%s/stored.nds", T);
   CHECK(n == 1 && astra_zip_extract(path, &e[0], dest, NULL, NULL, err, sizeof(err)) && same_file(dest, "test.nds"), "extraction stockée : %s", err);
   free(e);

   snprintf(path, sizeof(path), "%s/games-zip64.zip", F);
   CHECK(astra_zip_list(path, &e, &n, err, sizeof(err)) && n == 1, "liste ZIP64 : %s", err);
   snprintf(dest, sizeof(dest), "%s/zip64.gb", T);
   CHECK(n == 1 && astra_zip_extract(path, &e[0], dest, NULL, NULL, err, sizeof(err)) && same_file(dest, "test.gb"), "extraction ZIP64 : %s", err);
   free(e);

   snprintf(path, sizeof(path), "%s/games-corrupt.zip", F);
   if (astra_zip_list(path, &e, &n, err, sizeof(err)))
   {
      i = find_entry(e, n, "Dossier/Mon jeu GBA.gba");
      snprintf(dest, sizeof(dest), "%s/corrompu.gba", T);
      CHECK(i < 0 || !astra_zip_extract(path, &e[i], dest, NULL, NULL, err, sizeof(err)), "archive corrompue refusée");
      {
         FILE *f = fopen(dest, "rb");
         CHECK(f == NULL, "aucun fichier partiel laissé");
         if (f) fclose(f);
      }
      free(e);
   }

   snprintf(path, sizeof(path), "%s/games-truncated.zip", F);
   CHECK(!astra_zip_list(path, &e, &n, err, sizeof(err)) && strstr(err, "endommag"), "archive tronquée : %s", err);

   snprintf(path, sizeof(path), "%s/zip-lzma-python.zip", F);
   if (astra_zip_list(path, &e, &n, err, sizeof(err)))
   {
      size_t k;
      int refused = 0;
      for (k = 0; k < n; k++)
         if (e[k].method == 14)
         {
            snprintf(dest, sizeof(dest), "%s/lzma.bin", T);
            refused = !astra_zip_extract(path, &e[k], dest, NULL, NULL, err, sizeof(err)) && strstr(err, "méthode");
         }
      CHECK(refused, "ZIP-LZMA refusé avec explication");
      free(e);
   }
}

int main(int argc, char **argv)
{
   if (argc < 3) { fprintf(stderr, "usage: %s fixtures tmp\n", argv[0]); return 2; }
   F = argv[1];
   T = argv[2];
   test_detection();
   test_zip();
   printf("Import : %d assertions, %d échec(s)\n", assertions, failures);
   return failures ? 1 : 0;
}
