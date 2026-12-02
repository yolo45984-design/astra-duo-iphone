/*
 * Astra Duo iPhone — rendu matériel Vulkan des moteurs (Dolphin, Azahar)
 * par MoltenVK. Le moteur dessine dans une image Vulkan ; Astra attend la fin
 * de son travail puis récupère la texture Metal correspondante pour l'afficher.
 * GPL-3.0-or-later.
 */
#ifndef ASTRA_VULKAN_H
#define ASTRA_VULKAN_H

#include <stdbool.h>
#include <stddef.h>
#include "libretro.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Mémorise l'interface de négociation fournie par le moteur (peut être NULL). */
void astra_vk_set_negotiation(const struct retro_hw_render_context_negotiation_interface *iface);

/* Crée instance et appareil selon la négociation du moteur. */
bool astra_vk_create(char *err, size_t err_len);

/* Interface remise au moteur via GET_HW_RENDER_INTERFACE. */
const struct retro_hw_render_interface *astra_vk_interface(void);

/* Fin d'image : soumet le travail en attente, attend le GPU et renvoie la
 * texture Metal (id<MTLTexture> non retenu) de l'image fournie par le moteur. */
void *astra_vk_finish_frame(void);

/* Appareil Metal utilisé par MoltenVK (id<MTLDevice> non retenu), ou NULL. */
void *astra_vk_metal_device(void);

void astra_vk_destroy(void);
bool astra_vk_ready(void);
const char *astra_vk_device_name(void);

#ifdef __cplusplus
}
#endif
#endif
