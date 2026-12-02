/*
 * Astra Duo iPhone — lecture d'archives ZIP (stockées ou Deflate, ZIP64).
 * Les entrées sont extraites en flux vers un fichier, avec contrôle CRC-32
 * et refus des chemins qui sortent du dossier de destination.
 * GPL-3.0-or-later.
 */
#ifndef ASTRA_ZIP_H
#define ASTRA_ZIP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct astra_zip_entry
{
   char     name[512];
   uint64_t compressed_size;
   uint64_t uncompressed_size;
   uint64_t local_header_offset;
   uint32_t crc32;
   uint16_t method;       /* 0 = stocké, 8 = Deflate */
   uint16_t flags;
   bool     directory;
   bool     encrypted;
} astra_zip_entry;

/* Liste le répertoire central. *entries est alloué (free()). */
bool astra_zip_list(const char *path, astra_zip_entry **entries, size_t *count,
      char *err, size_t err_len);

/* Progression : renvoyer false pour annuler. */
typedef bool (*astra_zip_progress)(void *ctx, uint64_t done, uint64_t total);

/* Extrait une entrée vers dest_path (écrit dans dest_path.part puis renomme). */
bool astra_zip_extract(const char *zip_path, const astra_zip_entry *entry,
      const char *dest_path, astra_zip_progress progress, void *ctx,
      char *err, size_t err_len);

/* Nom de fichier final sans dossiers ni caractères dangereux. */
void astra_zip_safe_basename(const char *name, char *out, size_t out_len);

#ifdef __cplusplus
}
#endif
#endif
