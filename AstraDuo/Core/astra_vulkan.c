/* Astra Duo iPhone — rendu Vulkan (MoltenVK) des moteurs libretro. GPL-3.0-or-later. */
#if !defined(__APPLE__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#define VK_USE_PLATFORM_METAL_EXT 1
#include "astra_vulkan.h"
#include "libretro_vulkan.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SYNC_IMAGES 2
#define MAX_PENDING 16
#define MAX_EXT 64
#define TEX_CACHE 8

static struct
{
   const struct retro_hw_render_context_negotiation_interface_vulkan *neg;
   VkInstance instance;
   VkPhysicalDevice gpu;
   VkDevice device;
   VkQueue queue;
   uint32_t queue_family;
   bool own_device;
   bool own_instance;
   VkFence fence;
   pthread_mutex_t queue_lock;
   bool lock_ready;
   struct retro_hw_render_interface_vulkan iface;
   /* état de l'image courante */
   struct retro_vulkan_image image;
   bool has_image;
   VkSemaphore wait_sems[MAX_PENDING];
   uint32_t wait_count;
   VkCommandBuffer cmds[MAX_PENDING];
   uint32_t cmd_count;
   VkSemaphore signal_sem;
   uint32_t sync_index;
   /* exportation Metal */
   PFN_vkExportMetalObjectsEXT export_fn;
   void *mtl_device;
   struct { VkImage image; void *texture; } cache[TEX_CACHE];
   unsigned cache_next;
   char device_name[256];
} V;

void astra_vk_set_negotiation(const struct retro_hw_render_context_negotiation_interface *iface)
{
   V.neg = (const struct retro_hw_render_context_negotiation_interface_vulkan *)iface;
}

/* ---------- interface remise au moteur ---------- */

static void set_image(void *handle, const struct retro_vulkan_image *image,
      uint32_t num_semaphores, const VkSemaphore *semaphores, uint32_t src_queue_family)
{
   uint32_t i;
   (void)handle; (void)src_queue_family;
   if (!image)
   {
      V.has_image = false;
      return;
   }
   V.image = *image;
   V.has_image = true;
   V.wait_count = 0;
   for (i = 0; i < num_semaphores && i < MAX_PENDING; i++)
      V.wait_sems[V.wait_count++] = semaphores[i];
}

static uint32_t get_sync_index(void *handle) { (void)handle; return V.sync_index; }
static uint32_t get_sync_index_mask(void *handle) { (void)handle; return (1u << SYNC_IMAGES) - 1u; }

static void set_command_buffers(void *handle, uint32_t num, const VkCommandBuffer *cmd)
{
   uint32_t i;
   (void)handle;
   V.cmd_count = 0;
   for (i = 0; i < num && i < MAX_PENDING; i++)
      V.cmds[V.cmd_count++] = cmd[i];
}

/* Astra attend la fin de chaque image : les ressources d'un index sont toujours libres. */
static void wait_sync_index(void *handle) { (void)handle; }
static void lock_queue(void *handle) { (void)handle; if (V.lock_ready) pthread_mutex_lock(&V.queue_lock); }
static void unlock_queue(void *handle) { (void)handle; if (V.lock_ready) pthread_mutex_unlock(&V.queue_lock); }
static void set_signal_semaphore(void *handle, VkSemaphore s) { (void)handle; V.signal_sem = s; }

/* ---------- création ---------- */

static bool has_extension(const VkExtensionProperties *list, uint32_t n, const char *name)
{
   uint32_t i;
   for (i = 0; i < n; i++)
      if (!strcmp(list[i].extensionName, name))
         return true;
   return false;
}

static void add_unique(const char **list, uint32_t *n, const char *name)
{
   uint32_t i;
   for (i = 0; i < *n; i++)
      if (!strcmp(list[i], name))
         return;
   if (*n < MAX_EXT)
      list[(*n)++] = name;
}

/* Extensions d'instance qu'Astra ajoute à celles du moteur. */
static uint32_t instance_extras(const char **out, bool *portability)
{
   uint32_t count = 0, n = 0;
   VkExtensionProperties *props;
   *portability = false;
   vkEnumerateInstanceExtensionProperties(NULL, &count, NULL);
   props = (VkExtensionProperties *)calloc(count ? count : 1, sizeof(*props));
   if (!props)
      return 0;
   vkEnumerateInstanceExtensionProperties(NULL, &count, props);
   if (has_extension(props, count, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME))
   {
      out[n++] = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
      *portability = true;
   }
   if (has_extension(props, count, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME))
      out[n++] = VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME;
   free(props);
   return n;
}

static VkInstance create_instance_wrapper(void *opaque, const VkInstanceCreateInfo *info)
{
   const char *extras[4];
   const char *names[MAX_EXT];
   uint32_t n = 0, i, extra_count;
   bool portability;
   VkInstanceCreateInfo copy = *info;
   VkInstance instance = VK_NULL_HANDLE;
   (void)opaque;
   extra_count = instance_extras(extras, &portability);
   for (i = 0; i < info->enabledExtensionCount && n < MAX_EXT; i++)
      add_unique(names, &n, info->ppEnabledExtensionNames[i]);
   for (i = 0; i < extra_count; i++)
      add_unique(names, &n, extras[i]);
   copy.enabledExtensionCount   = n;
   copy.ppEnabledExtensionNames = names;
   if (portability)
      copy.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
   if (vkCreateInstance(&copy, NULL, &instance) != VK_SUCCESS)
      return VK_NULL_HANDLE;
   return instance;
}

/* Extensions d'appareil qu'Astra exige (si l'appareil les propose). */
static uint32_t device_extras(VkPhysicalDevice gpu, const char **out)
{
   uint32_t count = 0, n = 0;
   VkExtensionProperties *props;
   vkEnumerateDeviceExtensionProperties(gpu, NULL, &count, NULL);
   props = (VkExtensionProperties *)calloc(count ? count : 1, sizeof(*props));
   if (!props)
      return 0;
   vkEnumerateDeviceExtensionProperties(gpu, NULL, &count, props);
   if (has_extension(props, count, "VK_KHR_portability_subset"))
      out[n++] = "VK_KHR_portability_subset";
   if (has_extension(props, count, VK_EXT_METAL_OBJECTS_EXTENSION_NAME))
      out[n++] = VK_EXT_METAL_OBJECTS_EXTENSION_NAME;
   free(props);
   return n;
}

static VkDevice create_device_wrapper(VkPhysicalDevice gpu, void *opaque, const VkDeviceCreateInfo *info)
{
   const char *extras[4];
   const char *names[MAX_EXT];
   uint32_t n = 0, i, extra_count;
   VkDeviceCreateInfo copy = *info;
   VkDevice device = VK_NULL_HANDLE;
   (void)opaque;
   extra_count = device_extras(gpu, extras);
   for (i = 0; i < info->enabledExtensionCount && n < MAX_EXT; i++)
      add_unique(names, &n, info->ppEnabledExtensionNames[i]);
   for (i = 0; i < extra_count; i++)
      add_unique(names, &n, extras[i]);
   copy.enabledExtensionCount   = n;
   copy.ppEnabledExtensionNames = names;
   if (vkCreateDevice(gpu, &copy, NULL, &device) != VK_SUCCESS)
      return VK_NULL_HANDLE;
   return device;
}

static bool frontend_device(char *err, size_t err_len)
{
   uint32_t count = 0, i, family = UINT32_MAX;
   VkQueueFamilyProperties *families;
   float priority = 1.0f;
   VkDeviceQueueCreateInfo q;
   VkDeviceCreateInfo info;
   VkPhysicalDeviceFeatures features;
   const char *extras[4];
   uint32_t extra_count;

   vkGetPhysicalDeviceQueueFamilyProperties(V.gpu, &count, NULL);
   families = (VkQueueFamilyProperties *)calloc(count ? count : 1, sizeof(*families));
   if (!families)
      return false;
   vkGetPhysicalDeviceQueueFamilyProperties(V.gpu, &count, families);
   for (i = 0; i < count; i++)
      if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)
      {
         family = i;
         break;
      }
   free(families);
   if (family == UINT32_MAX)
   {
      snprintf(err, err_len, "Aucune file graphique Vulkan.");
      return false;
   }
   memset(&q, 0, sizeof(q));
   q.sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
   q.queueFamilyIndex = family;
   q.queueCount       = 1;
   q.pQueuePriorities = &priority;
   vkGetPhysicalDeviceFeatures(V.gpu, &features);
   extra_count = device_extras(V.gpu, extras);
   memset(&info, 0, sizeof(info));
   info.sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
   info.queueCreateInfoCount    = 1;
   info.pQueueCreateInfos       = &q;
   info.enabledExtensionCount   = extra_count;
   info.ppEnabledExtensionNames = extras;
   info.pEnabledFeatures        = &features;
   if (vkCreateDevice(V.gpu, &info, NULL, &V.device) != VK_SUCCESS)
   {
      snprintf(err, err_len, "Création de l'appareil Vulkan impossible.");
      return false;
   }
   vkGetDeviceQueue(V.device, family, 0, &V.queue);
   V.queue_family = family;
   V.own_device = true;
   return true;
}

static void export_metal_device(void)
{
   VkExportMetalDeviceInfoEXT dev;
   VkExportMetalObjectsInfoEXT objs;
   if (!V.export_fn)
      return;
   memset(&dev, 0, sizeof(dev));
   dev.sType = VK_STRUCTURE_TYPE_EXPORT_METAL_DEVICE_INFO_EXT;
   memset(&objs, 0, sizeof(objs));
   objs.sType = VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT;
   objs.pNext = &dev;
   V.export_fn(V.device, &objs);
   V.mtl_device = (void *)dev.mtlDevice;
}

bool astra_vk_create(char *err, size_t err_len)
{
   const struct retro_hw_render_context_negotiation_interface_vulkan *neg = V.neg;
   const VkApplicationInfo *app = NULL;
   VkApplicationInfo default_app;
   struct retro_vulkan_context ctx;
   uint32_t count = 0;
   VkPhysicalDevice gpus[8];
   VkFenceCreateInfo fci;

   if (err && err_len)
      err[0] = '\0';
   astra_vk_destroy();
   V.neg = neg;

   memset(&default_app, 0, sizeof(default_app));
   default_app.sType            = VK_STRUCTURE_TYPE_APPLICATION_INFO;
   default_app.pApplicationName = "Astra Duo";
   default_app.pEngineName      = "Astra Duo";
   default_app.apiVersion       = VK_API_VERSION_1_1;
   if (neg && neg->get_application_info)
      app = neg->get_application_info();
   if (!app)
      app = &default_app;

   /* Instance */
   if (neg && neg->interface_version >= 2 && neg->create_instance)
      V.instance = neg->create_instance(vkGetInstanceProcAddr, app, create_instance_wrapper, NULL);
   else
   {
      VkInstanceCreateInfo info;
      memset(&info, 0, sizeof(info));
      info.sType            = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
      info.pApplicationInfo = app;
      V.instance = create_instance_wrapper(NULL, &info);
   }
   if (V.instance == VK_NULL_HANDLE)
   {
      snprintf(err, err_len, "Vulkan (MoltenVK) indisponible : création de l'instance refusée.");
      return false;
   }
   V.own_instance = true;

   if (vkEnumeratePhysicalDevices(V.instance, &count, NULL) != VK_SUCCESS || count == 0)
   {
      snprintf(err, err_len, "Aucun processeur graphique Vulkan.");
      return false;
   }
   if (count > 8)
      count = 8;
   vkEnumeratePhysicalDevices(V.instance, &count, gpus);
   V.gpu = gpus[0];
   {
      VkPhysicalDeviceProperties props;
      vkGetPhysicalDeviceProperties(V.gpu, &props);
      snprintf(V.device_name, sizeof(V.device_name), "%s", props.deviceName);
   }

   /* Appareil : de préférence créé par le moteur, avec nos extensions en plus. */
   memset(&ctx, 0, sizeof(ctx));
   if (neg && neg->interface_version >= 2 && neg->create_device2)
   {
      if (!neg->create_device2(&ctx, V.instance, V.gpu, VK_NULL_HANDLE, vkGetInstanceProcAddr,
               create_device_wrapper, NULL))
      {
         snprintf(err, err_len, "Le moteur n'a pas pu créer son appareil Vulkan.");
         return false;
      }
   }
   else if (neg && neg->create_device)
   {
      const char *extras[4];
      uint32_t n = device_extras(V.gpu, extras);
      VkPhysicalDeviceFeatures none;
      memset(&none, 0, sizeof(none));
      if (!neg->create_device(&ctx, V.instance, V.gpu, VK_NULL_HANDLE, vkGetInstanceProcAddr,
               extras, n, NULL, 0, &none))
      {
         snprintf(err, err_len, "Le moteur n'a pas pu créer son appareil Vulkan.");
         return false;
      }
   }
   if (ctx.device != VK_NULL_HANDLE)
   {
      V.gpu = ctx.gpu ? ctx.gpu : V.gpu;
      V.device = ctx.device;
      V.queue = ctx.queue;
      V.queue_family = ctx.queue_family_index;
      /* L'appareil appartient au frontal ; destroy_device libère seulement les
         ressources annexes du moteur, avant la destruction de l'appareil. */
      V.own_device = true;
   }
   else if (!frontend_device(err, err_len))
      return false;

   memset(&fci, 0, sizeof(fci));
   fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
   if (vkCreateFence(V.device, &fci, NULL, &V.fence) != VK_SUCCESS)
   {
      snprintf(err, err_len, "Synchronisation Vulkan impossible.");
      return false;
   }
   pthread_mutex_init(&V.queue_lock, NULL);
   V.lock_ready = true;

   V.export_fn = (PFN_vkExportMetalObjectsEXT)vkGetDeviceProcAddr(V.device, "vkExportMetalObjectsEXT");
   if (!V.export_fn)
      V.export_fn = (PFN_vkExportMetalObjectsEXT)dlsym(RTLD_DEFAULT, "vkExportMetalObjectsEXT");
   if (!V.export_fn)
   {
      snprintf(err, err_len, "MoltenVK ne fournit pas l'export Metal (VK_EXT_metal_objects).");
      return false;
   }
   export_metal_device();

   memset(&V.iface, 0, sizeof(V.iface));
   V.iface.interface_type         = RETRO_HW_RENDER_INTERFACE_VULKAN;
   V.iface.interface_version      = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
   V.iface.handle                 = &V;
   V.iface.instance               = V.instance;
   V.iface.gpu                    = V.gpu;
   V.iface.device                 = V.device;
   V.iface.get_device_proc_addr   = vkGetDeviceProcAddr;
   V.iface.get_instance_proc_addr = vkGetInstanceProcAddr;
   V.iface.queue                  = V.queue;
   V.iface.queue_index            = V.queue_family;
   V.iface.set_image              = set_image;
   V.iface.get_sync_index         = get_sync_index;
   V.iface.get_sync_index_mask    = get_sync_index_mask;
   V.iface.set_command_buffers    = set_command_buffers;
   V.iface.wait_sync_index        = wait_sync_index;
   V.iface.lock_queue             = lock_queue;
   V.iface.unlock_queue           = unlock_queue;
   V.iface.set_signal_semaphore   = set_signal_semaphore;
   return true;
}

const struct retro_hw_render_interface *astra_vk_interface(void)
{
   return V.device ? (const struct retro_hw_render_interface *)&V.iface : NULL;
}

bool astra_vk_ready(void)
{
   return V.device != VK_NULL_HANDLE;
}

const char *astra_vk_device_name(void)
{
   return V.device_name;
}

void *astra_vk_metal_device(void)
{
   return V.mtl_device;
}

static void *texture_for(VkImage image)
{
   unsigned i;
   VkExportMetalTextureInfoEXT tex;
   VkExportMetalObjectsInfoEXT objs;
   for (i = 0; i < TEX_CACHE; i++)
      if (V.cache[i].image == image && V.cache[i].texture)
         return V.cache[i].texture;
   memset(&tex, 0, sizeof(tex));
   tex.sType = VK_STRUCTURE_TYPE_EXPORT_METAL_TEXTURE_INFO_EXT;
   tex.image = image;
   tex.plane = VK_IMAGE_ASPECT_PLANE_0_BIT;
   memset(&objs, 0, sizeof(objs));
   objs.sType = VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT;
   objs.pNext = &tex;
   V.export_fn(V.device, &objs);
   if (!tex.mtlTexture)
      return NULL;
   V.cache[V.cache_next].image = image;
   V.cache[V.cache_next].texture = (void *)tex.mtlTexture;
   V.cache_next = (V.cache_next + 1) % TEX_CACHE;
   return (void *)tex.mtlTexture;
}

void *astra_vk_finish_frame(void)
{
   VkPipelineStageFlags stages[MAX_PENDING];
   VkSubmitInfo si;
   uint32_t i;
   VkResult rc;
   if (!V.device)
      return NULL;
   for (i = 0; i < V.wait_count; i++)
      stages[i] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
   memset(&si, 0, sizeof(si));
   si.sType                = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.waitSemaphoreCount   = V.wait_count;
   si.pWaitSemaphores      = V.wait_count ? V.wait_sems : NULL;
   si.pWaitDstStageMask    = V.wait_count ? stages : NULL;
   si.commandBufferCount   = V.cmd_count;
   si.pCommandBuffers      = V.cmd_count ? V.cmds : NULL;
   si.signalSemaphoreCount = V.signal_sem ? 1 : 0;
   si.pSignalSemaphores    = V.signal_sem ? &V.signal_sem : NULL;

   /* Le signal de la barrière couvre aussi tout le travail soumis avant sur la file. */
   lock_queue(NULL);
   rc = vkQueueSubmit(V.queue, 1, &si, V.fence);
   unlock_queue(NULL);
   V.wait_count = 0;
   V.cmd_count  = 0;
   V.signal_sem = VK_NULL_HANDLE;
   if (rc != VK_SUCCESS)
      return NULL;
   vkWaitForFences(V.device, 1, &V.fence, VK_TRUE, 2000000000ull);
   vkResetFences(V.device, 1, &V.fence);
   V.sync_index = (V.sync_index + 1) % SYNC_IMAGES;
   if (!V.has_image || V.image.create_info.image == VK_NULL_HANDLE)
      return NULL;
   return texture_for(V.image.create_info.image);
}

void astra_vk_destroy(void)
{
   if (V.device)
   {
      vkDeviceWaitIdle(V.device);
      if (V.fence)
         vkDestroyFence(V.device, V.fence, NULL);
      if (V.neg && V.neg->destroy_device)
         V.neg->destroy_device();
      if (V.own_device)
         vkDestroyDevice(V.device, NULL);
   }
   if (V.instance && V.own_instance)
      vkDestroyInstance(V.instance, NULL);
   if (V.lock_ready)
      pthread_mutex_destroy(&V.queue_lock);
   memset(&V, 0, sizeof(V));
}
