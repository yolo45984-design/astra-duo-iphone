/*
 * Astra Duo iPhone — mémoire exécutable pour les recompilateurs (JIT).
 * Adapté de RetroArch pkg/apple/JITSupport.m (GPL-3.0, d'après UTM / osy).
 * GPL-3.0-or-later.
 */
#import <Foundation/Foundation.h>
#import "AstraJIT.h"

#include <dlfcn.h>
#include <mach/mach.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/ucontext.h>
#include <unistd.h>

extern int csops(pid_t pid, unsigned int ops, void *useraddr, size_t usersize);
#define CS_OPS_STATUS 0
#define CS_DEBUGGED   0x10000000

/* Réserve bénie en une fois : même taille que RetroArch, suffisante pour
 * Dolphin (cache de code PowerPC) et les autres recompilateurs. */
#define ASTRA_EXEC_POOL_SIZE (544UL * 1024 * 1024)
#define ASTRA_EXEC_LEDGER 64

static void  *pool_rx;
static void  *pool_rw;
static size_t pool_size;
static size_t pool_used;
static pthread_mutex_t pool_lock = PTHREAD_MUTEX_INITIALIZER;
static char status_text[256] = "JIT non vérifié";

typedef struct { void *rx, *rw; size_t size; bool dual; } ledger_entry;
static ledger_entry ledger[ASTRA_EXEC_LEDGER];
static unsigned ledger_count;

static bool debugger_attached(void)
{
   int flags = 0;
   return csops(getpid(), CS_OPS_STATUS, &flags, sizeof(flags)) == 0 && (flags & CS_DEBUGGED);
}

static bool requires_dual_map(void)
{
   if (@available(iOS 26.0, *))
      return true;
   return false;
}

/* Les appareils récents (A15 et plus) ont TXM ; dans le doute, on suppose TXM :
 * bénir inutilement coûte du temps, ne pas bénir empêche l'exécution. */
static bool device_has_txm(void)
{
   static bool has_txm = false;
   static dispatch_once_t once;
   dispatch_once(&once, ^{
      if (!requires_dual_map())
         return;
      NSFileManager *fm = [NSFileManager defaultManager];
      NSArray<NSString *> *roots = @[@"/System/Volumes/Preboot", @"/private/preboot"];
      bool checked = false;
      for (NSString *root in roots)
      {
         NSArray<NSString *> *items = [fm contentsOfDirectoryAtPath:root error:nil];
         for (NSString *entry in items)
         {
            NSString *base = nil;
            if (entry.length == 36)
            {
               NSString *boot = [[root stringByAppendingPathComponent:entry] stringByAppendingPathComponent:@"boot"];
               for (NSString *sub in [fm contentsOfDirectoryAtPath:boot error:nil])
                  if (sub.length == 96) { base = [boot stringByAppendingPathComponent:sub]; break; }
            }
            else if (entry.length == 96)
               base = [root stringByAppendingPathComponent:entry];
            if (!base)
               continue;
            NSString *img = [base stringByAppendingPathComponent:@"usr/standalone/firmware/FUD/Ap,TrustedExecutionMonitor.img4"];
            checked = true;
            if (access(img.fileSystemRepresentation, F_OK) == 0)
               has_txm = true;
            break;
         }
         if (has_txm)
            break;
      }
      if (!checked)
         has_txm = true;
   });
   return has_txm;
}

#if defined(__arm64__)
static volatile sig_atomic_t brk_trapped;
static void brk_trap_handler(int sig, siginfo_t *info, void *ctx)
{
   (void)sig; (void)info;
   brk_trapped = 1;
   ((ucontext_t *)ctx)->uc_mcontext->__ss.__pc += 4;
}
#endif

/* Demande au script universal.js de StikDebug de bénir une zone R-X
 * (brk #0xf00d, x16 = 1). Sans débogueur, le SIGTRAP est intercepté. */
static bool bless_region(void *ptr, size_t size)
{
#if defined(__arm64__)
   struct sigaction prev, act;
   memset(&act, 0, sizeof(act));
   act.sa_sigaction = brk_trap_handler;
   act.sa_flags = SA_SIGINFO;
   sigemptyset(&act.sa_mask);
   sigaction(SIGTRAP, &act, &prev);
   brk_trapped = 0;
   __asm__ volatile(
      "mov x0, %0\n"
      "mov x1, %1\n"
      "mov x16, #1\n"
      "brk #0xf00d"
      :: "r"(ptr), "r"(size)
      : "x0", "x1", "x16", "memory");
   sigaction(SIGTRAP, &prev, NULL);
   return !brk_trapped;
#else
   (void)ptr; (void)size;
   return false;
#endif
}

/* Demande au débogueur de se détacher (brk #0xf00d, x16 = 0). */
static void detach_debugger(void)
{
#if defined(__arm64__)
   struct sigaction prev, act;
   memset(&act, 0, sizeof(act));
   act.sa_sigaction = brk_trap_handler;
   act.sa_flags = SA_SIGINFO;
   sigemptyset(&act.sa_mask);
   sigaction(SIGTRAP, &act, &prev);
   __asm__ volatile("mov x16, #0\nbrk #0xf00d" ::: "x16", "memory");
   sigaction(SIGTRAP, &prev, NULL);
#endif
}

static void *rw_mirror(void *rx, size_t size)
{
   vm_address_t rw = 0;
   vm_prot_t cur = 0, max = 0;
   if (vm_remap(mach_task_self(), &rw, size, 0, VM_FLAGS_ANYWHERE, mach_task_self(),
            (vm_address_t)rx, FALSE, &cur, &max, VM_INHERIT_DEFAULT) != KERN_SUCCESS)
      return NULL;
   if (mprotect((void *)rw, size, PROT_READ | PROT_WRITE) != 0)
   {
      vm_deallocate(mach_task_self(), rw, size);
      return NULL;
   }
   return (void *)rw;
}

static bool create_pool(void)
{
   size_t page = (size_t)sysconf(_SC_PAGESIZE);
   size_t size = (ASTRA_EXEC_POOL_SIZE + page - 1) & ~(page - 1);
   void *rx = mmap(NULL, size, PROT_READ | PROT_EXEC, MAP_ANON | MAP_PRIVATE, -1, 0);
   void *rw;
   if (rx == MAP_FAILED)
      return false;
   if (device_has_txm() && !bless_region(rx, size))
   {
      munmap(rx, size);
      return false;
   }
   rw = rw_mirror(rx, size);
   if (!rw)
   {
      munmap(rx, size);
      return false;
   }
   pool_rx = rx;
   pool_rw = rw;
   pool_size = size;
   pool_used = 0;
   detach_debugger();
   return true;
}

void astra_jit_boot(void)
{
   if (!debugger_attached())
   {
      snprintf(status_text, sizeof(status_text), "%s", astra_jit_possible()
            ? "JIT inactif : ouvre Astra Duo depuis StikDebug pour l'activer."
            : "JIT indisponible : signature sans débogage.");
      return;
   }
   if (!requires_dual_map())
   {
      snprintf(status_text, sizeof(status_text), "%s", "JIT actif (débogueur attaché).");
      return;
   }
   if (create_pool())
      snprintf(status_text, sizeof(status_text), "JIT actif : %zu Mo réservés pour les recompilateurs.",
            pool_size / (1024 * 1024));
   else
      snprintf(status_text, sizeof(status_text), "%s",
            "JIT refusé : StikDebug est attaché mais sans le script universal.js.");
}

bool astra_jit_available(void)
{
   if (pool_rx)
      return true;
   if (!debugger_attached())
      return false;
   return !requires_dual_map();
}

bool astra_jit_possible(void)
{
   static bool possible;
   static dispatch_once_t once;
   dispatch_once(&once, ^{
      NSString *path = [[NSBundle mainBundle] pathForResource:@"embedded" ofType:@"mobileprovision"];
      if (!path)
         return;
      NSData *raw = [NSData dataWithContentsOfFile:path];
      NSString *text = [[NSString alloc] initWithData:raw encoding:NSISOLatin1StringEncoding];
      NSRange open = [text rangeOfString:@"<plist"], close = [text rangeOfString:@"</plist>"];
      if (open.location == NSNotFound || close.location == NSNotFound)
         return;
      NSString *xml = [text substringWithRange:NSMakeRange(open.location, NSMaxRange(close) - open.location)];
      NSDictionary *profile = [NSPropertyListSerialization propertyListWithData:[xml dataUsingEncoding:NSISOLatin1StringEncoding]
            options:0 format:NULL error:NULL];
      possible = [profile[@"Entitlements"][@"get-task-allow"] boolValue];
   });
   return possible;
}

bool astra_jit_capable_query(void)
{
   /* iOS 26 : la question booléenne ne suffit plus, les moteurs passent par EXEC_MEM_ALLOC. */
   if (requires_dual_map())
      return false;
   return astra_jit_available();
}

const char *astra_jit_status(void)
{
   return status_text;
}

bool astra_exec_mem_alloc(struct retro_exec_mem_alloc *a)
{
   size_t page = (size_t)sysconf(_SC_PAGESIZE);
   bool ok = false;
   if (!a)
      return false;
   pthread_mutex_lock(&pool_lock);
   if (pool_rx)
   {
      if (a->size == 0)
      {
         a->mode = RETRO_EXEC_MEM_MODE_DUAL_MAP;
         a->rx = a->rw = NULL;
         ok = true;
      }
      else
      {
         size_t size = (a->size + page - 1) & ~(page - 1);
         if (pool_used + size <= pool_size)
         {
            a->mode = RETRO_EXEC_MEM_MODE_DUAL_MAP;
            a->rx = (uint8_t *)pool_rx + pool_used;
            a->rw = (uint8_t *)pool_rw + pool_used;
            a->size = size;
            pool_used += size;
            ok = true;
         }
      }
      pthread_mutex_unlock(&pool_lock);
      return ok;
   }
   if (!debugger_attached() || requires_dual_map())
   {
      pthread_mutex_unlock(&pool_lock);
      return false;
   }
   /* Avant iOS 26 : une seule projection, le moteur bascule W^X lui-même. */
   if (a->size == 0)
   {
      a->mode = RETRO_EXEC_MEM_MODE_WX_TOGGLE;
      a->rx = a->rw = NULL;
      ok = true;
   }
   else if (ledger_count < ASTRA_EXEC_LEDGER)
   {
      size_t size = (a->size + page - 1) & ~(page - 1);
      void *ptr = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
      if (ptr != MAP_FAILED)
      {
         a->mode = RETRO_EXEC_MEM_MODE_WX_TOGGLE;
         a->rx = a->rw = ptr;
         a->size = size;
         ledger[ledger_count++] = (ledger_entry){ ptr, ptr, size, false };
         ok = true;
      }
   }
   pthread_mutex_unlock(&pool_lock);
   return ok;
}

bool astra_exec_mem_free(struct retro_exec_mem_free *f)
{
   unsigned i;
   if (!f || !f->rx)
      return false;
   pthread_mutex_lock(&pool_lock);
   if (pool_rx)
   {
      /* La réserve est rendue en bloc à la fin de la partie. */
      pthread_mutex_unlock(&pool_lock);
      return true;
   }
   for (i = 0; i < ledger_count; i++)
      if (ledger[i].rx == f->rx || ledger[i].rw == f->rx)
      {
         munmap(ledger[i].rx, ledger[i].size);
         ledger[i] = ledger[--ledger_count];
         pthread_mutex_unlock(&pool_lock);
         return true;
      }
   pthread_mutex_unlock(&pool_lock);
   return false;
}

void astra_exec_mem_reset(void)
{
   unsigned i;
   pthread_mutex_lock(&pool_lock);
   for (i = 0; i < ledger_count; i++)
      munmap(ledger[i].rx, ledger[i].size);
   ledger_count = 0;
   pool_used = 0;
   pthread_mutex_unlock(&pool_lock);
}
