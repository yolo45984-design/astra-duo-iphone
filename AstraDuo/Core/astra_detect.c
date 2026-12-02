/* Astra Duo iPhone — reconnaissance des formats. GPL-3.0-or-later. */
#if !defined(__APPLE__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "astra_detect.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static bool at(const uint8_t *b, size_t len, size_t off, const char *magic, size_t n)
{
   return off + n <= len && memcmp(b + off, magic, n) == 0;
}

static uint32_t be32(const uint8_t *p)
{
   return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint32_t le32(const uint8_t *p)
{
   return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Logo Nintendo de l'en-tête Game Boy (48 octets à 0x104). */
static const uint8_t gb_logo[48] = {
   0xCE,0xED,0x66,0x66,0xCC,0x0D,0x00,0x0B,0x03,0x73,0x00,0x83,0x00,0x0C,0x00,0x0D,
   0x00,0x08,0x11,0x1F,0x88,0x89,0x00,0x0E,0xDC,0xCC,0x6E,0xE6,0xDD,0xDD,0xD9,0x99,
   0xBB,0xBB,0x67,0x63,0x6E,0x0E,0xEC,0xCC,0xDD,0xDC,0x99,0x9F,0xBB,0xB9,0x33,0x3E
};

static bool gb_header(const uint8_t *b, size_t len)
{
   unsigned check = 0, i;
   if (len < 0x150)
      return false;
   if (memcmp(b + 0x104, gb_logo, 4) != 0) /* même tolérance que l'édition Android */
      return false;
   for (i = 0x134; i <= 0x14c; i++)
      check = check - b[i] - 1;
   return (check & 0xff) == b[0x14d];
}

static bool gba_header(const uint8_t *b, size_t len)
{
   unsigned check = 0, i;
   if (len < 0xc0 || b[0xb2] != 0x96)
      return false;
   for (i = 0xa0; i <= 0xbc; i++)
      check = (check - b[i]) & 0xff;
   return ((check - 0x19) & 0xff) == b[0xbd];
}

static uint16_t crc16_modbus(const uint8_t *p, size_t n)
{
   uint16_t crc = 0xffff;
   size_t i;
   int k;
   for (i = 0; i < n; i++)
   {
      crc ^= p[i];
      for (k = 0; k < 8; k++)
         crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
   }
   return crc;
}

static bool ds_header(const uint8_t *b, size_t len)
{
   uint16_t stored;
   uint32_t arm9, arm7, size9, size7;
   if (len < 0x160)
      return false;
   arm9 = le32(b + 0x20); arm7 = le32(b + 0x30); size9 = le32(b + 0x2c); size7 = le32(b + 0x3c);
   if (arm9 < 0x200 || arm7 < 0x200 || !size9 || !size7 || arm9 > 0x20000000u || arm7 > 0x20000000u)
      return false;
   stored = (uint16_t)(b[0x15e] | (b[0x15f] << 8));
   return crc16_modbus(b, 0x15e) == stored;
}

astra_kind astra_detect(const uint8_t *b, size_t len, const char *ext)
{
   if (!b || !len)
      return ASTRA_KIND_EMPTY;
   if (at(b, len, 0, "7z\xBC\xAF\x27\x1C", 6))
      return ASTRA_KIND_7Z;
   if (at(b, len, 0, "PK\x03\x04", 4) || at(b, len, 0, "PK\x05\x06", 4) || at(b, len, 0, "PK\x07\x08", 4))
      return ASTRA_KIND_ZIP;
   if (at(b, len, 0, "\x1F\x8B", 2))
      return ASTRA_KIND_GZIP;
   if (at(b, len, 0, "Rar!\x1A\x07", 6))
      return ASTRA_KIND_RAR;
   if (at(b, len, 0, "PFS0", 4) || at(b, len, 0x100, "HEAD", 4) || at(b, len, 0x10, "NRO0", 4))
      return ASTRA_KIND_SWITCH;
   if (at(b, len, 0, "WUD\0", 4) || at(b, len, 0, "WUX\0", 4) || at(b, len, 0, "WUA\0", 4))
      return ASTRA_KIND_WIIU;
   if (at(b, len, 0, "3DSX", 4))
      return ASTRA_KIND_3DSX;
   if (at(b, len, 0x100, "NCSD", 4))
      return ASTRA_KIND_3DS_CCI;
   if (at(b, len, 0x100, "NCCH", 4))
      return ASTRA_KIND_3DS_CXI;
   if (len >= 0x20 && le32(b) == 0x2020 && ext && !strcmp(ext, "cia"))
      return ASTRA_KIND_CIA;
   if (ds_header(b, len))
      return ASTRA_KIND_DS;
   if (at(b, len, 0x1c, "\xC2\x33\x9F\x3D", 4))
      return ASTRA_KIND_GC_DISC;
   if (at(b, len, 0x18, "\x5D\x1C\x9E\xA3", 4))
      return ASTRA_KIND_WII;
   if (at(b, len, 0, "RVZ\x01", 4))
      return ASTRA_KIND_GC_RVZ;
   if (at(b, len, 0, "\x01\xC0\x0B\xB1", 4))
      return ASTRA_KIND_GC_GCZ;
   if (at(b, len, 0, "CISO", 4))
      return ASTRA_KIND_GC_CISO;
   if (gb_header(b, len))
      return (b[0x143] & 0x80) ? ASTRA_KIND_GBC : ASTRA_KIND_GB;
   if (gba_header(b, len))
      return ASTRA_KIND_GBA;
   if (ext && (!strcmp(ext, "pkg") || !strcmp(ext, "pup") || !strcmp(ext, "sfo")))
      return ASTRA_KIND_PS3;
   {
      size_t i = 0;
      char text[16];
      size_t n = 0;
      if (len >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF)
         i = 3;
      while (i < len && isspace(b[i]))
         i++;
      while (i < len && n < sizeof(text) - 1)
         text[n++] = (char)tolower(b[i++]);
      text[n] = '\0';
      if (!strncmp(text, "<!doctype html", 14) || !strncmp(text, "<html", 5) || !strncmp(text, "<head", 5))
         return ASTRA_KIND_HTML;
   }
   return ASTRA_KIND_UNKNOWN;
}

const char *astra_kind_system(astra_kind kind)
{
   switch (kind)
   {
      case ASTRA_KIND_DS: return "ds";
      case ASTRA_KIND_3DS_CCI:
      case ASTRA_KIND_3DS_CXI:
      case ASTRA_KIND_3DSX: return "3ds";
      case ASTRA_KIND_GB: return "gb";
      case ASTRA_KIND_GBC: return "gbc";
      case ASTRA_KIND_GBA: return "gba";
      case ASTRA_KIND_GC_DISC:
      case ASTRA_KIND_GC_RVZ:
      case ASTRA_KIND_GC_GCZ:
      case ASTRA_KIND_GC_CISO: return "gc";
      default: return NULL;
   }
}

const char *astra_system_for_extension(const char *ext)
{
   if (!ext) return NULL;
   if (!strcmp(ext, "nds")) return "ds";
   if (!strcmp(ext, "3ds") || !strcmp(ext, "cci") || !strcmp(ext, "cxi") || !strcmp(ext, "3dsx") || !strcmp(ext, "app")) return "3ds";
   if (!strcmp(ext, "gb")) return "gb";
   if (!strcmp(ext, "gbc")) return "gbc";
   if (!strcmp(ext, "gba")) return "gba";
   if (!strcmp(ext, "iso") || !strcmp(ext, "gcm") || !strcmp(ext, "rvz") || !strcmp(ext, "gcz") || !strcmp(ext, "ciso") || !strcmp(ext, "dol")) return "gc";
   return NULL;
}

const char *astra_kind_refusal(astra_kind kind, const char *ext)
{
   switch (kind)
   {
      case ASTRA_KIND_EMPTY: return "Le fichier est vide.";
      case ASTRA_KIND_7Z: return "Les archives .7z ne s'ouvrent pas sur iPhone : extrais le jeu avec l'app Fichiers, puis ajoute-le.";
      case ASTRA_KIND_RAR: return "Les archives .rar ne sont pas prises en charge : extrais le jeu, puis ajoute-le.";
      case ASTRA_KIND_GZIP: return "Les archives .gz ne sont pas prises en charge : extrais le jeu, puis ajoute-le.";
      case ASTRA_KIND_HTML: return "Ce fichier est une page web, pas un jeu : le téléchargement n'a probablement pas abouti.";
      case ASTRA_KIND_WII: return "Ce disque est un jeu Wii. La version iPhone d'Astra lance les jeux GameCube.";
      case ASTRA_KIND_SWITCH: return "Les jeux Switch ne sont pas pris en charge sur iPhone.";
      case ASTRA_KIND_WIIU: return "Les jeux Wii U ne sont pas pris en charge sur iPhone.";
      case ASTRA_KIND_PS3: return "Les jeux PS3 ne sont pas pris en charge sur iPhone.";
      case ASTRA_KIND_CIA: return "Les installations 3DS .cia ne sont pas prises en charge : utilise une copie déchiffrée .3ds, .cci ou .cxi.";
      case ASTRA_KIND_UNKNOWN:
         if (ext && astra_system_for_extension(ext))
            return NULL; /* reconnu par l'extension (homebrew, .3ds chiffré à vérifier par le moteur) */
         return "Format non reconnu. Formats acceptés : .nds, .3ds, .cci, .cxi, .3dsx, .gb, .gbc, .gba, .iso / .gcm GameCube, .rvz, .gcz, .ciso, .dol, ou une archive .zip.";
      default:
         return NULL;
   }
}

static void read_text(FILE *f, long off, size_t n, char *out)
{
   size_t i, got;
   out[0] = '\0';
   if (fseek(f, off, SEEK_SET) != 0)
      return;
   got = fread(out, 1, n, f);
   out[got] = '\0';
   for (i = 0; i < got; i++)
      if (out[i] == '\0')
      {
         out[i] = '\0';
         break;
      }
   while (got && out[got - 1] == ' ')
      out[--got] = '\0';
}

static bool all_alnum_upper(const char *s, size_t n)
{
   size_t i;
   if (strlen(s) != n)
      return false;
   for (i = 0; i < n; i++)
      if (!(isupper((unsigned char)s[i]) || isdigit((unsigned char)s[i])))
         return false;
   return true;
}

void astra_rom_code(const char *path, const char *system, char *out, size_t out_len)
{
   FILE *f;
   char t[32];
   if (!out || !out_len)
      return;
   out[0] = '\0';
   if (!path || !system || !(f = fopen(path, "rb")))
      return;
   if (!strcmp(system, "ds"))
   {
      read_text(f, 12, 4, t);
      if (all_alnum_upper(t, 4)) snprintf(out, out_len, "%s", t);
   }
   else if (!strcmp(system, "gba"))
   {
      read_text(f, 0xac, 4, t);
      if (all_alnum_upper(t, 4)) snprintf(out, out_len, "%s", t);
   }
   else if (!strcmp(system, "gc"))
   {
      read_text(f, 0, 4, t);
      if (all_alnum_upper(t, 4)) snprintf(out, out_len, "%s", t);
   }
   else if (!strcmp(system, "3ds"))
   {
      long base = 0;
      uint8_t w[4];
      read_text(f, 0x100, 4, t);
      if (!strcmp(t, "NCSD") && fseek(f, 0x120, SEEK_SET) == 0 && fread(w, 1, 4, f) == 4)
         base = (long)le32(w) * 512L;
      read_text(f, base + 0x100, 4, t);
      if (!strcmp(t, "NCCH"))
      {
         read_text(f, base + 0x150, 16, t);
         if (strlen(t) == 10 && !strncmp(t, "CTR-", 4) && isupper((unsigned char)t[4]) && t[5] == '-' &&
               all_alnum_upper(t + 6, 4))
            snprintf(out, out_len, "%s", t);
      }
   }
   fclose(f);
}

bool astra_dol_valid(const uint8_t *b, size_t len, uint64_t file_size)
{
   uint32_t entry;
   int i, sections = 0;
   if (len < 0x100)
      return false;
   entry = be32(b + 0xe0);
   for (i = 0; i < 18; i++)
   {
      uint64_t offset  = be32(b + i * 4);
      uint64_t address = be32(b + 0x48 + i * 4);
      uint64_t size    = be32(b + 0x90 + i * 4);
      if (!size)
         continue;
      if (offset < 0x100 || offset + ((size + 31) & ~31ull) > file_size ||
            address < 0x80000000ull || address + size > 0x81800000ull)
         return false;
      if (i < 7 && entry >= address && entry < address + size)
         sections++;
   }
   return sections > 0;
}
