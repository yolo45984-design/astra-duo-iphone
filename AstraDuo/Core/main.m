/*
 * Astra Duo iPhone — point d'entrée.
 * La réserve JIT doit être créée avant l'interface : StikDebug s'attache au
 * lancement, bénit la réserve, puis se détache.
 * GPL-3.0-or-later.
 */
#import <UIKit/UIKit.h>
#import "AstraJIT.h"

int main(int argc, char *argv[])
{
   astra_jit_boot();
   @autoreleasepool {
      return UIApplicationMain(argc, argv, nil, @"AppDelegate");
   }
}
