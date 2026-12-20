#include "aot_abi.h"

#include <stdio.h>
#include <string.h>

#ifdef DSMR_VITA_SDK
#include <psp2/kernel/processmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#endif

static unsigned char guest_memory[32 * 1024 * 1024];
static uint32_t guest_size = sizeof(guest_memory);

static uint32_t read_guest(void *memory, uint32_t address, uint8_t *dst,
                           uint32_t size) {
  (void)memory;
  if (address > guest_size || size > guest_size - address)
    return 0;
  memcpy(dst, guest_memory + address, size);
  return 1;
}

static uint32_t write_guest(void *memory, uint32_t address, const uint8_t *src,
                            uint32_t size) {
  (void)memory;
  if (address > guest_size || size > guest_size - address)
    return 0;
  memcpy(guest_memory + address, src, size);
  return 1;
}

int main(void) {
#ifdef DSMR_VITA_SDK
  int image_loaded = 0;
  int image_fd = sceIoOpen("ux0:data/DeadSpaceMobileRestored/guest-memory.bin",
                           SCE_O_RDONLY, 0);
  if (image_fd >= 0) {
    SceSSize bytes = sceIoRead(image_fd, guest_memory, sizeof(guest_memory));
    sceIoClose(image_fd);
    if (bytes > 0) {
      guest_size = sizeof(guest_memory);
      image_loaded = 1;
    }
  }
#else
  int image_loaded = 0;
#endif
  DSAotFrame frame;
  memset(&frame, 0, sizeof(frame));
  frame.memory = guest_memory;
  frame.read = read_guest;
  frame.write = write_guest;
  frame.regs[13] = 0x01f00000u;
  frame.regs[15] = 0x3af0u;
  frame.ticks_left = 100000;

  uint32_t status = DS_AOT_CONTINUE;
  unsigned calls = 0;
  unsigned binder_hits = 0;
  uint32_t first_binder_arg = 0;
  uint32_t trace_pc[64] = {0};
  uint32_t trace_status[64] = {0};
  while (calls < 1000 && frame.ticks_left != 0 && status == DS_AOT_CONTINUE) {
    if (calls < 64) trace_pc[calls] = frame.regs[15];
    if (frame.regs[15] == 0x008c1740u) {
      if (binder_hits == 0) first_binder_arg = frame.regs[12];
      ++binder_hits;
      frame.regs[0] = 0;
      frame.regs[15] = frame.regs[14];
      --frame.ticks_left;
      status = DS_AOT_CONTINUE;
      if (calls < 64) trace_status[calls] = status;
      ++calls;
      continue;
    }
    status = ds_aot_dispatch(&frame, frame.regs[15]);
    if (calls < 64) trace_status[calls] = status;
    ++calls;
  }
  printf("dsmr_aot_probe status=%u calls=%u pc=0x%08x ticks=%llu\n",
         status, calls, frame.regs[15],
         (unsigned long long)frame.ticks_left);
  printf("dsmr_aot_probe guest_sha256=%02x%02x%02x%02x image_base=0x%08x\n",
         ds_aot_guest_sha256()[0], ds_aot_guest_sha256()[1],
         ds_aot_guest_sha256()[2], ds_aot_guest_sha256()[3],
         ds_aot_guest_image_base());
#ifdef DSMR_VITA_SDK
  {
    char report[1024];
    int length = snprintf(report, sizeof(report),
                          "status=%u calls=%u pc=0x%08x ticks=%llu fault=0x%08x svc=%u image_loaded=%d binder_hits=%u first_binder_arg=0x%08x\n"
                          "regs=%08x,%08x,%08x,%08x,%08x\n"
                          "guest_sha256=%02x%02x%02x%02x image_base=0x%08x\n"
                          "trace=",
                          status, calls, frame.regs[15],
                          (unsigned long long)frame.ticks_left, frame.fault_encoding,
                          frame.svc_number, image_loaded, binder_hits,
                          first_binder_arg,
                          frame.regs[0], frame.regs[1], frame.regs[2],
                          frame.regs[3], frame.regs[4],
                          ds_aot_guest_sha256()[0], ds_aot_guest_sha256()[1],
                          ds_aot_guest_sha256()[2], ds_aot_guest_sha256()[3],
                          ds_aot_guest_image_base());
    for (unsigned i = 0; i < calls && i < 64 && length > 0 &&
                         (unsigned)length < sizeof(report); ++i) {
      int added = snprintf(report + length, sizeof(report) - (size_t)length,
                           "%s%08x/%u", i == 0 ? "" : ",", trace_pc[i],
                           trace_status[i]);
      if (added <= 0) break;
      length += added;
    }
    if ((unsigned)length < sizeof(report) - 1) report[length++] = '\n';
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/DeadSpaceMobileRestored", 0777);
    int fd = sceIoOpen("ux0:data/DeadSpaceMobileRestored/aot-probe.txt",
                       SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0600);
    if (fd >= 0) {
      sceIoWrite(fd, report, (SceSize)length);
      sceIoClose(fd);
    }
  }
  sceKernelExitProcess(status == DS_AOT_MISSING_PC ? 1 : 0);
#endif
  return status == DS_AOT_MISSING_PC ? 1 : 0;
}

