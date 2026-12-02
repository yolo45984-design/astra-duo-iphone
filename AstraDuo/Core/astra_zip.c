/* Astra Duo iPhone — lecture ZIP / ZIP64 avec zlib. GPL-3.0-or-later. */
#if !defined(__APPLE__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "astra_zip.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include <zlib.h>

#define ZIP_MAX_ENTRIES 100000u
#define ZIP_CHUNK (256u * 1024u)

static void set_err(char *err, size_t len, const char *fmt, ...)
{
   va_list ap;
   if (!err || !len)
      return;
   va_start(ap, fmt);
   vsnprintf(err, len, fmt, ap);
   va_end(ap);
}

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint64_t le64(const uint8_t *p) { return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32); }

static bool seek_to(FILE *f, uint64_t off)
{
   return fseeko(f, (off_t)off, SEEK_SET) == 0;
}

static bool read_at(FILE *f, uint64_t off, void *buf, size_t len)
{
   return seek_to(f, off) && fread(buf, 1, len, f) == len;
}

void astra_zip_safe_basename(const char *name, char *out, size_t out_len)
{
   const char *base = name;
   const char *p;
   size_t n = 0;
   if (!out || !out_len)
      return;
   for (p = name; p && *p; p++)
      if (*p == '/' || *p == '\\')
         base = p + 1;
   for (p = base; p && *p && n + 1 < out_len; p++)
   {
      unsigned char c = (unsigned char)*p;
      if (c < 0x20 || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
         c = '_';
      out[n++] = (char)c;
   }
   out[n] = '\0';
   if (!strcmp(out, ".") || !strcmp(out, "..") || !out[0])
      snprintf(out, out_len, "jeu");
}

static bool unsafe_name(const char *name)
{
   const char *p = name;
   if (name[0] == '/' || name[0] == '\\')
      return true;
   while (*p)
   {
      const char *end = p;
      size_t len;
      while (*end && *end != '/' && *end != '\\')
         end++;
      len = (size_t)(end - p);
      if (len == 2 && p[0] == '.' && p[1] == '.')
         return true;
      p = *end ? end + 1 : end;
   }
   return false;
}

bool astra_zip_list(const char *path, astra_zip_entry **entries, size_t *count,
      char *err, size_t err_len)
{
   FILE *f;
   uint8_t *tail = NULL;
   uint64_t file_size, tail_len, eocd = UINT64_MAX;
   uint64_t cd_offset, cd_size, total;
   astra_zip_entry *list = NULL;
   size_t n = 0, i;
   uint64_t pos;

   *entries = NULL;
   *count   = 0;
   f = fopen(path, "rb");
   if (!f)
   {
      set_err(err, err_len, "Archive illisible : %s", strerror(errno));
      return false;
   }
   if (fseeko(f, 0, SEEK_END) != 0)
      goto corrupt;
   file_size = (uint64_t)ftello(f);
   if (file_size < 22)
      goto corrupt;

   /* Fin du répertoire central : 22 octets + commentaire (≤ 65535). */
   tail_len = file_size < 65557 ? file_size : 65557;
   tail = (uint8_t*)malloc((size_t)tail_len);
   if (!tail || !read_at(f, file_size - tail_len, tail, (size_t)tail_len))
      goto corrupt;
   for (pos = tail_len - 22 + 1; pos-- > 0;)
      if (le32(tail + pos) == 0x06054b50u)
      {
         eocd = file_size - tail_len + pos;
         break;
      }
   if (eocd == UINT64_MAX)
      goto corrupt;
   {
      const uint8_t *e = tail + (eocd - (file_size - tail_len));
      total     = le16(e + 10);
      cd_size   = le32(e + 12);
      cd_offset = le32(e + 16);
   }

   /* ZIP64 : localisateur juste avant la fin du répertoire central. */
   if ((total == 0xffff || cd_size == 0xffffffffu || cd_offset == 0xffffffffu) && eocd >= 20)
   {
      uint8_t loc[20], z64[56];
      if (read_at(f, eocd - 20, loc, sizeof(loc)) && le32(loc) == 0x07064b50u)
      {
         uint64_t z64_off = le64(loc + 8);
         if (!read_at(f, z64_off, z64, sizeof(z64)) || le32(z64) != 0x06064b50u)
            goto corrupt;
         total     = le64(z64 + 32);
         cd_size   = le64(z64 + 40);
         cd_offset = le64(z64 + 48);
      }
   }
   if (total > ZIP_MAX_ENTRIES || cd_offset > file_size || cd_size > file_size - cd_offset)
      goto corrupt;

   list = (astra_zip_entry*)calloc(total ? (size_t)total : 1, sizeof(*list));
   if (!list)
      goto corrupt;
   if (!seek_to(f, cd_offset))
      goto corrupt;
   for (i = 0; i < total; i++)
   {
      uint8_t h[46];
      uint16_t name_len, extra_len, comment_len;
      astra_zip_entry *e = &list[n];
      char name[1024];
      if (fread(h, 1, sizeof(h), f) != sizeof(h) || le32(h) != 0x02014b50u)
         goto corrupt;
      e->flags               = le16(h + 8);
      e->method              = le16(h + 10);
      e->crc32               = le32(h + 16);
      e->compressed_size     = le32(h + 20);
      e->uncompressed_size   = le32(h + 24);
      name_len               = le16(h + 28);
      extra_len              = le16(h + 30);
      comment_len            = le16(h + 32);
      e->local_header_offset = le32(h + 42);
      e->encrypted           = (e->flags & 1) != 0;
      if (name_len >= sizeof(name) || fread(name, 1, name_len, f) != name_len)
         goto corrupt;
      name[name_len] = '\0';
      snprintf(e->name, sizeof(e->name), "%.511s", name);
      e->directory = name_len > 0 && (name[name_len - 1] == '/' || name[name_len - 1] == '\\');
      if (extra_len)
      {
         uint8_t *extra = (uint8_t*)malloc(extra_len);
         size_t off = 0;
         if (!extra || fread(extra, 1, extra_len, f) != extra_len)
         {
            free(extra);
            goto corrupt;
         }
         while (off + 4 <= extra_len)
         {
            uint16_t id = le16(extra + off), sz = le16(extra + off + 2);
            const uint8_t *d = extra + off + 4;
            if (off + 4 + sz > extra_len)
               break;
            if (id == 0x0001)
            {
               size_t k = 0;
               if (e->uncompressed_size == 0xffffffffu && k + 8 <= sz) { e->uncompressed_size = le64(d + k); k += 8; }
               if (e->compressed_size == 0xffffffffu && k + 8 <= sz)   { e->compressed_size = le64(d + k); k += 8; }
               if (e->local_header_offset == 0xffffffffu && k + 8 <= sz) { e->local_header_offset = le64(d + k); k += 8; }
            }
            off += 4u + sz;
         }
         free(extra);
      }
      if (comment_len && fseeko(f, comment_len, SEEK_CUR) != 0)
         goto corrupt;
      if (unsafe_name(e->name))
         continue; /* ignoré : chemin hors du dossier */
      n++;
   }
   fclose(f);
   free(tail);
   *entries = list;
   *count   = n;
   return true;

corrupt:
   set_err(err, err_len, "L'archive ZIP est incomplète ou endommagée.");
   free(tail);
   free(list);
   fclose(f);
   return false;
}

bool astra_zip_extract(const char *zip_path, const astra_zip_entry *entry,
      const char *dest_path, astra_zip_progress progress, void *ctx,
      char *err, size_t err_len)
{
   FILE *in = NULL, *out = NULL;
   uint8_t lh[30];
   uint64_t data_off, remaining_in, written = 0;
   uint8_t *ibuf = NULL, *obuf = NULL;
   uLong crc = crc32(0L, Z_NULL, 0);
   z_stream zs;
   bool zs_ready = false;
   char part[1100] = {0};
   bool ok = false;

   if (entry->encrypted)
   {
      set_err(err, err_len, "Cette archive est protégée par mot de passe.");
      return false;
   }
   if (entry->method != 0 && entry->method != 8)
   {
      set_err(err, err_len, "Compression ZIP non prise en charge (méthode %u). Extrais l'archive avant import.",
            entry->method);
      return false;
   }
   in = fopen(zip_path, "rb");
   if (!in || !read_at(in, entry->local_header_offset, lh, sizeof(lh)) || le32(lh) != 0x04034b50u)
   {
      set_err(err, err_len, "L'archive ZIP est incomplète ou endommagée.");
      goto done;
   }
   data_off = entry->local_header_offset + 30u + le16(lh + 26) + le16(lh + 28);
   if (!seek_to(in, data_off))
   {
      set_err(err, err_len, "L'archive ZIP est incomplète ou endommagée.");
      goto done;
   }
   snprintf(part, sizeof(part), "%s.part", dest_path);
   out = fopen(part, "wb");
   if (!out)
   {
      set_err(err, err_len, "Écriture impossible : %s", strerror(errno));
      goto done;
   }
   ibuf = (uint8_t*)malloc(ZIP_CHUNK);
   obuf = (uint8_t*)malloc(ZIP_CHUNK);
   if (!ibuf || !obuf)
   {
      set_err(err, err_len, "Mémoire insuffisante pour l'extraction.");
      goto done;
   }
   remaining_in = entry->compressed_size;

   if (entry->method == 8)
   {
      memset(&zs, 0, sizeof(zs));
      if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
      {
         set_err(err, err_len, "Décompression impossible.");
         goto done;
      }
      zs_ready = true;
   }

   for (;;)
   {
      size_t want = remaining_in < ZIP_CHUNK ? (size_t)remaining_in : ZIP_CHUNK;
      size_t got;
      if (want == 0 && entry->method == 0)
         break;
      got = want ? fread(ibuf, 1, want, in) : 0;
      if (got != want)
      {
         set_err(err, err_len, "L'archive ZIP est incomplète.");
         goto done;
      }
      remaining_in -= got;
      if (entry->method == 0)
      {
         if (fwrite(ibuf, 1, got, out) != got)
         {
            set_err(err, err_len, "Espace de stockage insuffisant.");
            goto done;
         }
         crc = crc32(crc, ibuf, (uInt)got);
         written += got;
      }
      else
      {
         int rc = Z_OK;
         zs.next_in  = ibuf;
         zs.avail_in = (uInt)got;
         do
         {
            size_t produced;
            zs.next_out  = obuf;
            zs.avail_out = ZIP_CHUNK;
            rc = inflate(&zs, Z_NO_FLUSH);
            if (rc != Z_OK && rc != Z_STREAM_END && rc != Z_BUF_ERROR)
            {
               set_err(err, err_len, "Données compressées invalides dans l'archive.");
               goto done;
            }
            produced = ZIP_CHUNK - zs.avail_out;
            if (produced)
            {
               if (fwrite(obuf, 1, produced, out) != produced)
               {
                  set_err(err, err_len, "Espace de stockage insuffisant.");
                  goto done;
               }
               crc = crc32(crc, obuf, (uInt)produced);
               written += produced;
               if (written > entry->uncompressed_size)
               {
                  set_err(err, err_len, "Taille décompressée inattendue.");
                  goto done;
               }
            }
         } while (zs.avail_out == 0 && rc != Z_STREAM_END);
         if (rc == Z_STREAM_END)
            break;
         if (got == 0)
         {
            set_err(err, err_len, "L'archive ZIP est incomplète.");
            goto done;
         }
      }
      if (progress && !progress(ctx, written, entry->uncompressed_size))
      {
         set_err(err, err_len, "Import annulé.");
         goto done;
      }
   }

   if (written != entry->uncompressed_size || (uint32_t)crc != entry->crc32)
   {
      set_err(err, err_len, "Contrôle d'intégrité (CRC) échoué : l'archive est endommagée.");
      goto done;
   }
   if (fflush(out) != 0 || fsync(fileno(out)) != 0)
   {
      set_err(err, err_len, "Espace de stockage insuffisant.");
      goto done;
   }
   fclose(out);
   out = NULL;
   if (rename(part, dest_path) != 0)
   {
      set_err(err, err_len, "Finalisation impossible : %s", strerror(errno));
      goto done;
   }
   ok = true;

done:
   if (zs_ready)
      inflateEnd(&zs);
   free(ibuf);
   free(obuf);
   if (out)
      fclose(out);
   if (in)
      fclose(in);
   if (!ok && part[0])
      unlink(part);
   return ok;
}
