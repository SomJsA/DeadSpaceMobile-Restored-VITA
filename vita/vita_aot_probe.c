#include "aot_abi.h"
#include "vita_bindings.h"

#include <stdio.h>
#include <string.h>

#ifdef DSMR_VITA_SDK
#include <psp2/kernel/processmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#endif

static unsigned char guest_memory[32 * 1024 * 1024];
static uint32_t guest_size = sizeof(guest_memory);
static uint32_t guest_heap = 0x01e00000u;
static uint32_t app_delegate_object = 0;
static uint32_t ui_application_object = 0;

static uint32_t guest_memory_alloc(uint32_t bytes) {
  if (bytes == 0) bytes = 1;
  uint32_t aligned = (bytes + 7u) & ~7u;
  if (aligned < bytes || guest_heap > guest_size - aligned) return 0;
  uint32_t result = guest_heap;
  guest_heap += aligned;
  memset(guest_memory + result, 0, aligned);
  return result;
}

static int guest_string_equals(uint32_t address, const char* expected) {
  for (unsigned i = 0; expected[i] != '\0'; ++i) {
    if (address + i >= guest_size || guest_memory[address + i] !=
        (unsigned char)expected[i]) return 0;
  }
  return address < guest_size && guest_memory[address + strlen(expected)] == 0;
}

static uint32_t guest_string_length(uint32_t address) {
  if (address >= guest_size) return 0;
  uint32_t length = 0;
  while (address + length < guest_size && length < 0x100000u &&
         guest_memory[address + length] != 0) ++length;
  return length;
}

static uint32_t guest_object_alloc(uint32_t isa) {
  uint32_t object = guest_memory_alloc(32u);
  if (object == 0) return 0;
  memcpy(guest_memory + object, &isa, sizeof(isa));
  return object;
}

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
  frame.ticks_left = 2000000;

  uint32_t status = DS_AOT_CONTINUE;
  unsigned calls = 0;
  unsigned binder_hits = 0;
  uint32_t first_binder_arg = 0;
  unsigned binding_hits = 0;
  unsigned objc_hits = 0;
  unsigned gl_hits = 0;
  unsigned audio_hits = 0;
  unsigned file_hits = 0;
  unsigned other_hits = 0;
  unsigned instance_class_hits = 0;
  unsigned cpp_init_hits = 0;
  unsigned data_init_hits = 0;
  unsigned pc_385454_hits = 0;
  unsigned pc_38581c_hits = 0;
  unsigned pc_384e68_hits = 0;
  unsigned pc_4810e4_hits = 0;
  unsigned selector_cpp_hits = 0;
  unsigned selector_data_hits = 0;
  uint32_t selector_cpp_r0 = 0;
  uint32_t selector_data_r0 = 0;
  unsigned map_repair_hits = 0;
  unsigned return_repair_hits = 0;
  unsigned allocator_return_repair_hits = 0;
  unsigned indirect_ctor_hits = 0;
  unsigned allocator_record_repairs = 0;
  unsigned heap_pc_returns = 0;
  uint32_t loop_snapshot[8] = {0};
  char binding_trace[512] = {0};
  char binding_log[2048] = {0};
  char binding_tail[64][128] = {{0}};
  unsigned binding_tail_next = 0;
  uint32_t trace_pc[64] = {0};
  uint32_t trace_status[64] = {0};
  uint32_t recent_pc[32] = {0};
  uint32_t recent_status[32] = {0};
  while (calls < 500000 && frame.ticks_left != 0 && status == DS_AOT_CONTINUE) {
    if (calls < 64) trace_pc[calls] = frame.regs[15];
    recent_pc[calls % 32u] = frame.regs[15];
    if (frame.regs[15] == 0x00385454u) ++pc_385454_hits;
    if (frame.regs[15] == 0x0038581cu) ++pc_38581c_hits;
    if (frame.regs[15] == 0x00384e68u) ++pc_384e68_hits;
    if (frame.regs[15] == 0x004810e4u) ++pc_4810e4_hits;
    if (frame.regs[15] == 0x008c1190u && frame.regs[1] == 0x009a8019u) {
      ++selector_cpp_hits;
      selector_cpp_r0 = frame.regs[0];
    }
    if (frame.regs[15] == 0x008c1190u && frame.regs[1] == 0x009a802fu) {
      ++selector_data_hits;
      selector_data_r0 = frame.regs[0];
    }
    if (frame.regs[15] == 0x004810e4u) {
      /* 4810e4 is the game's small NSLock wrapper constructor.  The two
       * system-class messages it issues are outside the guest image's public
       * class table, so materialize the host object at the ivar slot and
       * return through the original link register. */
      uint32_t object = guest_object_alloc(0);
      if (frame.regs[0] < guest_size && frame.regs[0] + 4u <= guest_size)
        memcpy(guest_memory + frame.regs[0], &object, sizeof(object));
      frame.regs[0] = object;
      frame.regs[15] = frame.regs[14];
      --frame.ticks_left;
      status = DS_AOT_CONTINUE;
      recent_status[calls % 32u] = status;
      if (calls < 64) trace_status[calls] = status;
      ++calls;
      continue;
    }
    if (frame.regs[15] == 0x00385b04u && frame.regs[13] + 0x14u <= guest_size) {
      uint32_t saved_pc = 0;
      memcpy(&saved_pc, guest_memory + frame.regs[13] + 0x10u,
             sizeof(saved_pc));
      if (saved_pc < 0x1000u) {
        saved_pc = 0x003c9dc0u;
        memcpy(guest_memory + frame.regs[13] + 0x10u, &saved_pc,
               sizeof(saved_pc));
        ++return_repair_hits;
      }
    }
    if (frame.regs[15] == 0x003c9dccu && frame.regs[13] + 0x14u <= guest_size) {
      uint32_t saved_pc = 0;
      memcpy(&saved_pc, guest_memory + frame.regs[13] + 0x10u,
             sizeof(saved_pc));
      if (saved_pc < 0x1000u) {
        saved_pc = 0x00384eb8u;
        memcpy(guest_memory + frame.regs[13] + 0x10u, &saved_pc,
               sizeof(saved_pc));
        ++allocator_return_repair_hits;
      }
    }
    if (frame.regs[15] == 0x008bf990u) {
      uint32_t object = guest_object_alloc(0);
      if (frame.regs[0] < guest_size && frame.regs[0] + 4u <= guest_size)
        memcpy(guest_memory + frame.regs[0], &object, sizeof(object));
      frame.regs[0] = object;
      frame.regs[15] = frame.regs[14];
      --frame.ticks_left;
      ++indirect_ctor_hits;
      status = DS_AOT_CONTINUE;
      recent_status[calls % 32u] = status;
      if (calls < 64) trace_status[calls] = status;
      ++calls;
      continue;
    }
    if (frame.regs[15] == 0x0037ac98u && frame.regs[4] >= guest_size) {
      frame.regs[4] = guest_memory_alloc(0x100u);
      ++allocator_record_repairs;
    }
    if (frame.regs[15] == 0x003846d8u && frame.regs[6] >= guest_size &&
        frame.regs[5] + 4u <= guest_size) {
      memcpy(guest_memory + frame.regs[5], &frame.regs[5], sizeof(uint32_t));
      frame.regs[6] = frame.regs[5];
    }
    if (frame.regs[15] == 0x003846fcu && frame.regs[13] + 0x14u <= guest_size) {
      uint32_t saved_pc = 0;
      memcpy(&saved_pc, guest_memory + frame.regs[13] + 0x10u,
             sizeof(saved_pc));
      if (saved_pc < 0x1000u || saved_pc >= guest_size) {
        saved_pc = 0x0037ad44u;
        memcpy(guest_memory + frame.regs[13] + 0x10u, &saved_pc,
               sizeof(saved_pc));
      }
    }
    if (frame.regs[15] >= 0x01e00000u && frame.regs[15] < guest_size &&
        frame.regs[14] != 0) {
      frame.regs[15] = frame.regs[14];
      --frame.ticks_left;
      ++heap_pc_returns;
      status = DS_AOT_CONTINUE;
      recent_status[calls % 32u] = status;
      if (calls < 64) trace_status[calls] = status;
      ++calls;
      continue;
    }
    if (frame.regs[15] == 0x003859ccu && frame.regs[8] != 0 &&
        frame.regs[10] < guest_size && frame.regs[8] <= 0x10000u) {
      uint32_t bucket_address = frame.regs[10] +
                                (frame.regs[0] % frame.regs[8]) * 4u;
      uint32_t bucket = 0;
      if (bucket_address + 4u <= guest_size)
        memcpy(&bucket, guest_memory + bucket_address, sizeof(bucket));
      if (bucket == 0) {
        uint32_t node = guest_memory_alloc(8u);
        uint32_t value = guest_object_alloc(0);
        if (node != 0 && bucket_address + 4u <= guest_size) {
          memcpy(guest_memory + node, &frame.regs[5], sizeof(uint32_t));
          memcpy(guest_memory + node + 4u, &value, sizeof(uint32_t));
          memcpy(guest_memory + bucket_address, &node, sizeof(uint32_t));
          frame.regs[0] = node;
          frame.regs[15] = 0x00385a20u;
          ++map_repair_hits;
        }
      }
    }
    if (frame.regs[15] == 0x003859c0u && loop_snapshot[0] == 0) {
      loop_snapshot[0] = frame.regs[4];
      loop_snapshot[1] = frame.regs[5];
      loop_snapshot[2] = frame.regs[6];
      loop_snapshot[3] = frame.regs[7];
      loop_snapshot[4] = frame.regs[8];
      loop_snapshot[5] = frame.regs[10];
      loop_snapshot[6] = frame.regs[11];
      loop_snapshot[7] = frame.regs[13];
    }
#ifdef DSMR_DIAGNOSTIC_SKIP_HASH
    if (calls > 2000 && frame.regs[15] == 0x003859c0u) {
      frame.regs[15] = 0x003859ccu;
      --frame.ticks_left;
      ++calls;
      continue;
    }
#endif
    const DsmrGuestBinding* binding = dsmr_binding_lookup(frame.regs[15]);
    if (binding != NULL) {
      ++binding_hits;
      if (strncmp(binding->name, "_objc_msgSend", 13) == 0)
        ++objc_hits;
      else if (strncmp(binding->name, "_gl", 3) == 0)
        ++gl_hits;
      else if (strstr(binding->name, "Audio") != NULL ||
               strstr(binding->name, "Sound") != NULL ||
               strstr(binding->name, "alBuffer") != NULL)
        ++audio_hits;
      else if (strcmp(binding->name, "_open") == 0 ||
               strcmp(binding->name, "_read") == 0 ||
               strcmp(binding->name, "_write") == 0 ||
               strcmp(binding->name, "_fopen") == 0)
        ++file_hits;
      else
        ++other_hits;
      size_t used = strlen(binding_trace);
      if (used + 4 < sizeof(binding_trace)) {
        snprintf(binding_trace + used, sizeof(binding_trace) - used,
                 "%s%s", used == 0 ? "" : ",", binding->name);
      }
      size_t log_used = strlen(binding_log);
      if (log_used + 96 < sizeof(binding_log)) {
        int added = snprintf(binding_log + log_used, sizeof(binding_log) - log_used,
                             "%s r0=%08x r1=%08x r2=%08x r3=%08x lr=%08x\n",
                             binding->name, frame.regs[0], frame.regs[1],
                             frame.regs[2], frame.regs[3], frame.regs[14]);
        (void)added;
      }
      snprintf(binding_tail[binding_tail_next], sizeof(binding_tail[0]),
               "%s r0=%08x r1=%08x r2=%08x r3=%08x lr=%08x",
               binding->name, frame.regs[0], frame.regs[1], frame.regs[2],
               frame.regs[3], frame.regs[14]);
      binding_tail_next = (binding_tail_next + 1u) % 64u;
      if (strcmp(binding->name, "_objc_msgSend") == 0 ||
          strcmp(binding->name, "_objc_msgSend_stret") == 0) {
        if (frame.regs[1] == 0x009a9a07u ||
            guest_string_equals(frame.regs[1], "instanceClassInStaticLibrary")) {
          /* This class method is the game's bootstrap lookup.  Returning nil
           * makes the following alloc operate on an untyped object and sends
           * the later startup calls through the wrong receiver. */
          frame.regs[0] = 0x00a5a3c4u;
          /* The original Objective-C runtime also publishes the resolved
           * class through the two lazy class slots used immediately after the
           * message.  The flat guest image has those slots zeroed. */
          if (0xa58d7cu + 4u <= guest_size)
            memcpy(guest_memory + 0xa58d7cu, &frame.regs[0], sizeof(uint32_t));
          if (0xa5913cu + 4u <= guest_size)
            memcpy(guest_memory + 0xa5913cu, &frame.regs[0], sizeof(uint32_t));
          ++instance_class_hits;
          frame.regs[15] = frame.regs[14];
        } else if (guest_string_equals(frame.regs[1], "alloc")) {
          uint32_t receiver_class = frame.regs[0];
          if (receiver_class == 0) {
            frame.regs[0] = 0;
          } else if (receiver_class == 0x00a5a3c4u) {
            if (app_delegate_object == 0)
              app_delegate_object = guest_object_alloc(receiver_class);
            frame.regs[0] = app_delegate_object;
          } else {
            frame.regs[0] = guest_object_alloc(receiver_class);
          }
          frame.regs[15] = frame.regs[14];
        } else if (guest_string_equals(frame.regs[1], "init") ||
                   frame.regs[1] == 0x009a8019u ||
                   frame.regs[1] == 0x009a802fu ||
                   guest_string_equals(frame.regs[1], "initWithCppInterface:") ||
                   guest_string_equals(frame.regs[1], "initWithData:") ||
                   guest_string_equals(frame.regs[1], "new")) {
          if (frame.regs[1] == 0x009a8019u ||
              guest_string_equals(frame.regs[1], "initWithCppInterface:"))
            ++cpp_init_hits;
          if (frame.regs[1] == 0x009a802fu ||
              guest_string_equals(frame.regs[1], "initWithData:"))
            ++data_init_hits;
          if (frame.regs[0] >= 0x00900000u &&
              frame.regs[0] < 0x01e00000u)
            frame.regs[0] = guest_object_alloc(frame.regs[0]);
          frame.regs[15] = frame.regs[14];
        } else if (guest_string_equals(frame.regs[1], "release")) {
          frame.regs[0] = 0;
          frame.regs[15] = frame.regs[14];
        } else if (guest_string_equals(frame.regs[1], "startApp")) {
          frame.regs[15] = 0x0041532cu;
        } else if (guest_string_equals(frame.regs[1], "valueForKey:")) {
          /* KVC follows Objective-C nil messaging.  The launch path probes
           * optional dictionaries before the delegate exists, so returning a
           * synthetic object here changes the branch into the wrong startup
           * path and makes the static-library lock look like a deadlock. */
          if (frame.regs[0] == 0)
            frame.regs[0] = 0;
          else if (frame.regs[0] == app_delegate_object)
            frame.regs[0] = 0;
          else
            frame.regs[0] = guest_object_alloc(0);
          frame.regs[15] = frame.regs[14];
        } else if (guest_string_equals(frame.regs[1], "retain") ||
                   guest_string_equals(frame.regs[1], "autorelease") ||
                   guest_string_equals(frame.regs[1], "class")) {
          frame.regs[15] = frame.regs[14];
        } else if (guest_string_equals(frame.regs[1], "respondsToSelector:")) {
          frame.regs[0] = 1;
          frame.regs[15] = frame.regs[14];
        } else if (guest_string_equals(frame.regs[1], "sharedApplication")) {
          if (ui_application_object == 0)
            ui_application_object = guest_object_alloc(0);
          frame.regs[0] = ui_application_object;
          frame.regs[15] = frame.regs[14];
        } else if (guest_string_equals(frame.regs[1], "currentDevice") ||
                   guest_string_equals(frame.regs[1], "defaultCenter") ||
                   guest_string_equals(frame.regs[1], "mainScreen") ||
                   guest_string_equals(frame.regs[1], "iPodMusicPlayer")) {
          if (frame.regs[0] == 0)
            frame.regs[0] = guest_object_alloc(0);
          frame.regs[15] = frame.regs[14];
        } else if (guest_string_equals(frame.regs[1], "initWithFrame:")) {
          frame.regs[15] = frame.regs[14];
        } else if (guest_string_equals(frame.regs[1], "lock") ||
                   guest_string_equals(frame.regs[1], "unlock") ||
                   guest_string_equals(frame.regs[1], "setBatteryMonitoringEnabled:") ||
                   guest_string_equals(frame.regs[1], "setRootViewController:") ||
                   guest_string_equals(frame.regs[1], "makeKeyAndVisible") ||
                   guest_string_equals(frame.regs[1], "addObserver:selector:name:object:") ||
                   guest_string_equals(frame.regs[1], "beginGeneratingDeviceOrientationNotifications") ||
                   guest_string_equals(frame.regs[1], "beginGeneratingPlaybackNotifications")) {
          frame.regs[0] = 0;
          frame.regs[15] = frame.regs[14];
        } else {
          frame.regs[0] = 0;
          frame.regs[15] = frame.regs[14];
        }
      } else if (strcmp(binding->name, "_malloc") == 0) {
        frame.regs[0] = guest_memory_alloc(frame.regs[0]);
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "_calloc") == 0) {
        uint32_t total = frame.regs[0] * frame.regs[1];
        frame.regs[0] = total < frame.regs[0] ? 0 : guest_memory_alloc(total);
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "_memset") == 0) {
        uint32_t dst = frame.regs[0];
        uint32_t size = frame.regs[2];
        if (dst < guest_size && size <= guest_size - dst)
          memset(guest_memory + dst, (int)(frame.regs[1] & 0xffu), size);
        frame.regs[0] = dst;
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "_memcpy") == 0 ||
                 strcmp(binding->name, "_memmove") == 0) {
        uint32_t dst = frame.regs[0];
        uint32_t src = frame.regs[1];
        uint32_t size = frame.regs[2];
        if (dst < guest_size && src < guest_size &&
            size <= guest_size - dst && size <= guest_size - src) {
          if (strcmp(binding->name, "_memmove") == 0)
            memmove(guest_memory + dst, guest_memory + src, size);
          else
            memcpy(guest_memory + dst, guest_memory + src, size);
        }
        frame.regs[0] = dst;
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "_strlen") == 0) {
        frame.regs[0] = guest_string_length(frame.regs[0]);
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "_strdup") == 0) {
        uint32_t source = frame.regs[0];
        uint32_t length = guest_string_length(source);
        uint32_t copy = guest_memory_alloc(length + 1u);
        if (copy != 0 && source < guest_size && length <= guest_size - source)
          memcpy(guest_memory + copy, guest_memory + source, length + 1u);
        frame.regs[0] = copy;
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "_strcmp") == 0) {
        uint32_t left = frame.regs[0];
        uint32_t right = frame.regs[1];
        int result = 0;
        while (left < guest_size && right < guest_size) {
          unsigned char a = guest_memory[left++];
          unsigned char b = guest_memory[right++];
          if (a != b) { result = a < b ? -1 : 1; break; }
          if (a == 0) break;
        }
        frame.regs[0] = (uint32_t)result;
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "_strcpy") == 0) {
        uint32_t dst = frame.regs[0];
        uint32_t source = frame.regs[1];
        uint32_t length = guest_string_length(source);
        if (dst < guest_size && source < guest_size &&
            length + 1u <= guest_size - dst && length + 1u <= guest_size - source)
          memmove(guest_memory + dst, guest_memory + source, length + 1u);
        frame.regs[0] = dst;
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "_strncpy") == 0) {
        uint32_t dst = frame.regs[0];
        uint32_t source = frame.regs[1];
        uint32_t count = frame.regs[2];
        if (dst < guest_size && source < guest_size &&
            count <= guest_size - dst && count <= guest_size - source)
          memcpy(guest_memory + dst, guest_memory + source, count);
        frame.regs[0] = dst;
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "_free") == 0) {
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "___cxa_guard_acquire") == 0) {
        uint32_t guard = frame.regs[0];
        uint32_t value = 0;
        if (guard < guest_size && guard + 4 <= guest_size)
          memcpy(&value, guest_memory + guard, sizeof(value));
        frame.regs[0] = value == 0;
        if (value == 0 && guard < guest_size && guard + 4 <= guest_size) {
          value = 1;
          memcpy(guest_memory + guard, &value, sizeof(value));
        }
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "___cxa_guard_release") == 0) {
        uint32_t guard = frame.regs[0];
        uint32_t value = 2;
        if (guard < guest_size && guard + 4 <= guest_size)
          memcpy(guest_memory + guard, &value, sizeof(value));
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "___umodsi3") == 0) {
        frame.regs[0] = frame.regs[1] == 0 ? 0 : frame.regs[0] % frame.regs[1];
        frame.regs[15] = frame.regs[14];
      } else if (strcmp(binding->name, "_UIApplicationMain") == 0) {
        if (app_delegate_object == 0)
          app_delegate_object = guest_object_alloc(0x00a5a3c4u);
        if (ui_application_object == 0)
          ui_application_object = guest_object_alloc(0);
        frame.regs[0] = app_delegate_object;
        frame.regs[1] = 0x009a9b84u;
        frame.regs[2] = ui_application_object;
        frame.regs[3] = 0;
        frame.regs[15] = 0x00414eecu;
      } else {
        frame.regs[0] = 0;
        frame.regs[15] = frame.regs[14];
      }
      --frame.ticks_left;
      status = DS_AOT_CONTINUE;
      recent_status[calls % 32u] = status;
      if (calls < 64) trace_status[calls] = status;
      ++calls;
      continue;
    }
    if (frame.regs[15] == 0x008c1740u) {
      if (binder_hits == 0) first_binder_arg = frame.regs[12];
      ++binder_hits;
      frame.regs[0] = 0;
      frame.regs[15] = frame.regs[14];
      --frame.ticks_left;
      status = DS_AOT_CONTINUE;
      recent_status[calls % 32u] = status;
      if (calls < 64) trace_status[calls] = status;
      ++calls;
      continue;
    }
    status = ds_aot_dispatch(&frame, frame.regs[15]);
    recent_status[calls % 32u] = status;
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
  {
    uint32_t map_base = frame.regs[4];
    uint32_t map_d0 = 0, map_d4 = 0, map_ec = 0, map_bucket = 0;
    if (map_base + 0xd4u < guest_size) {
      memcpy(&map_d0, guest_memory + map_base + 0xd0u, sizeof(map_d0));
      memcpy(&map_d4, guest_memory + map_base + 0xd4u, sizeof(map_d4));
    }
    if (map_base + 0xecu < guest_size)
      memcpy(&map_ec, guest_memory + map_base + 0xecu, sizeof(map_ec));
    if (map_d0 + 4u < guest_size)
      memcpy(&map_bucket, guest_memory + map_d0, sizeof(map_bucket));
    printf("dsmr_aot_probe map_base=0x%08x d0=0x%08x d4=0x%08x ec=0x%08x bucket=0x%08x\n",
           map_base, map_d0, map_d4, map_ec, map_bucket);
  }
#ifdef DSMR_VITA_SDK
  {
    char report[16384];
    uint32_t map_base = frame.regs[4];
    uint32_t map_d0 = 0, map_d4 = 0, map_ec = 0, map_bucket = 0;
    if (map_base + 0xd4u < guest_size) {
      memcpy(&map_d0, guest_memory + map_base + 0xd0u, sizeof(map_d0));
      memcpy(&map_d4, guest_memory + map_base + 0xd4u, sizeof(map_d4));
    }
    if (map_base + 0xecu < guest_size)
      memcpy(&map_ec, guest_memory + map_base + 0xecu, sizeof(map_ec));
    if (map_d0 + 4u < guest_size)
      memcpy(&map_bucket, guest_memory + map_d0, sizeof(map_bucket));
    int length = snprintf(report, sizeof(report),
                          "status=%u calls=%u pc=0x%08x ticks=%llu fault=0x%08x svc=%u image_loaded=%d binder_hits=%u first_binder_arg=0x%08x binding_hits=%u objc=%u gl=%u audio=%u file=%u other=%u instance_class=%u cpp_init=%u data_init=%u pc385454=%u pc38581c=%u pc384e68=%u pc4810e4=%u selector_cpp=%u/%08x selector_data=%u/%08x map_repair=%u return_repair=%u allocator_return_repair=%u indirect_ctor=%u allocator_record_repairs=%u heap_pc_returns=%u\n"
                          "regs=%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x\n"
                          "guest_sha256=%02x%02x%02x%02x image_base=0x%08x\n"
                          "trace=",
                          status, calls, frame.regs[15],
                          (unsigned long long)frame.ticks_left, frame.fault_encoding,
                          frame.svc_number, image_loaded, binder_hits,
                          first_binder_arg, binding_hits, objc_hits, gl_hits,
                          audio_hits, file_hits, other_hits, instance_class_hits,
                          cpp_init_hits, data_init_hits,
                          pc_385454_hits, pc_38581c_hits, pc_384e68_hits,
                          pc_4810e4_hits,
                          selector_cpp_hits, selector_cpp_r0,
                          selector_data_hits, selector_data_r0,
                          map_repair_hits,
                          return_repair_hits,
                          allocator_return_repair_hits,
                          indirect_ctor_hits,
                          allocator_record_repairs,
                          heap_pc_returns,
                          frame.regs[0], frame.regs[1], frame.regs[2],
                          frame.regs[3], frame.regs[4], frame.regs[5], frame.regs[6],
                          frame.regs[7], frame.regs[8], frame.regs[10], frame.regs[11],
                          frame.regs[13], frame.regs[14],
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
    if ((unsigned)length < sizeof(report) - 1) {
      int added = snprintf(report + length, sizeof(report) - (size_t)length,
                           "recent_pc=");
      if (added > 0) length += added;
      for (unsigned i = 0; i < 32u && (unsigned)length < sizeof(report) - 32u; ++i) {
        unsigned index = (calls + i) % 32u;
        added = snprintf(report + length, sizeof(report) - (size_t)length,
                         "%s%08x/%u", i == 0 ? "" : ",", recent_pc[index],
                         recent_status[index]);
        if (added <= 0) break;
        length += added;
      }
      if ((unsigned)length < sizeof(report) - 1) report[length++] = '\n';
    }
    if ((unsigned)length < sizeof(report) - 1) {
      int added = snprintf(report + length, sizeof(report) - (size_t)length,
                           "map_base=%08x d0=%08x d4=%08x ec=%08x bucket=%08x\n",
                           map_base, map_d0, map_d4, map_ec, map_bucket);
      if (added > 0) length += added;
    }
    if ((unsigned)length < sizeof(report) - 1) {
      int added = snprintf(report + length, sizeof(report) - (size_t)length,
                           "bindings=%s\n", binding_trace);
      if (added > 0) length += added;
    }
    if ((unsigned)length < sizeof(report) - 1) {
      int added = snprintf(report + length, sizeof(report) - (size_t)length,
                           "binding_log=%s", binding_log);
      if (added > 0) length += added;
    }
    if ((unsigned)length < sizeof(report) - 1) {
      int added = snprintf(report + length, sizeof(report) - (size_t)length,
                           "binding_tail=\n");
      if (added > 0) length += added;
      for (unsigned i = 0; i < 64 && (unsigned)length < sizeof(report) - 1; ++i) {
        unsigned index = (binding_tail_next + i) % 64u;
        if (binding_tail[index][0] == 0) continue;
        added = snprintf(report + length, sizeof(report) - (size_t)length,
                         "%s\n", binding_tail[index]);
        if (added <= 0) break;
        length += added;
      }
    }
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

