#include <stdio.h>

#ifdef DSMR_VITA_SDK
#include <psp2/kernel/processmgr.h>
#endif

int main(void) {
  puts("DeadSpaceMobile-Restored Vita probe");
  puts("stage=data-free-vita-entry");
  puts("game_data_read=false");
#ifdef DSMR_VITA_SDK
  sceKernelExitProcess(0);
#endif
  return 0;
}

