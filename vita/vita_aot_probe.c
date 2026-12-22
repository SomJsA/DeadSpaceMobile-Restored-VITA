#include "aot_abi.h"
#include "vita_bindings.h"

#include <stdio.h>
#include <string.h>
#include <math.h>

/* Darwin ARMv7 calls pass the floating-point bits in core registers. */
static float dsmr_bits_float(uint32_t bits) {
  float value;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

static uint32_t dsmr_float_bits(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  return bits;
}

static double dsmr_bits_double(uint32_t low, uint32_t high) {
  uint64_t bits = (uint64_t)low | ((uint64_t)high << 32);
  double value;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

static uint64_t dsmr_double_bits(double value) {
  uint64_t bits;
  memcpy(&bits, &value, sizeof(bits));
  return bits;
}

static uint32_t guest_signed_quotient(uint32_t dividend, uint32_t divisor) {
  if (divisor == 0u) return 0u;
  const uint32_t dividend_magnitude = (dividend >> 31) ? 0u - dividend : dividend;
  const uint32_t divisor_magnitude = (divisor >> 31) ? 0u - divisor : divisor;
  const uint32_t quotient = dividend_magnitude / divisor_magnitude;
  /* Use register-width arithmetic even for the INT32_MIN / -1 overflow. */
  return ((dividend ^ divisor) >> 31) ? 0u - quotient : quotient;
}

#ifndef DSMR_CALL_BUDGET
#define DSMR_CALL_BUDGET 7000000u
#endif
#ifndef DSMR_TICK_BUDGET
#define DSMR_TICK_BUDGET UINT64_MAX
#endif

#ifdef DSMR_VITA_SDK
#include <psp2/kernel/processmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#endif

#if defined(DSMR_VITA_SDK) && defined(DSMR_TRACE_PC_RING)
enum { PC_RING_CAPACITY = 65536, PC_RING_LINE_BYTES = 40 };
typedef struct {
  unsigned dispatch;
  uint32_t pc, lr, cpsr;
} PcRingEntry;

static PcRingEntry pc_ring[PC_RING_CAPACITY];
static unsigned pc_ring_next, pc_ring_count;

static void write_pc_ring(void) {
  int fd = sceIoOpen("ux0:data/DeadSpaceMobileRestored/aot-pc-ring.txt",
                    SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0600);
  if (fd < 0) return;

  char batch[4096];
  unsigned oldest = pc_ring_count == PC_RING_CAPACITY ? pc_ring_next : 0u;
  unsigned index = 0;
  while (index < pc_ring_count) {
    size_t used = 0;
    while (index < pc_ring_count && sizeof(batch) - used >= PC_RING_LINE_BYTES) {
      const PcRingEntry *entry = &pc_ring[(oldest + index) % PC_RING_CAPACITY];
      int length = snprintf(batch + used, PC_RING_LINE_BYTES, "%u %08x %08x %08x\n",
                            entry->dispatch, (unsigned)entry->pc,
                            (unsigned)entry->lr, (unsigned)entry->cpsr);
      if (length <= 0 || length >= PC_RING_LINE_BYTES) {
        sceIoClose(fd);
        return;
      }
      used += (size_t)length;
      ++index;
    }
    for (size_t written = 0; written < used;) {
      SceSSize count = sceIoWrite(fd, batch + written, (SceSize)(used - written));
      if (count <= 0) {
        sceIoClose(fd);
        return;
      }
      written += (size_t)count;
    }
  }
  sceIoClose(fd);
}
#endif

static unsigned char guest_memory[32 * 1024 * 1024];
static uint32_t guest_size = sizeof(guest_memory);
static uint32_t guest_heap = 0x01e00000u;
static uint32_t app_delegate_object = 0;
static uint32_t ui_application_object = 0;

static uint32_t guest_memory_alloc(uint32_t bytes) {
  if (bytes == 0) bytes = 1;
  uint32_t aligned = (bytes + 7u) & ~7u;
  if (aligned < bytes || aligned > guest_size - guest_heap) return 0;
  uint32_t result = guest_heap;
  guest_heap += aligned;
  memset(guest_memory + result, 0, aligned);
  return result;
}

static int guest_string_equals(uint32_t address, const char *expected) {
  size_t length = strlen(expected);
  return address < guest_size && length < guest_size - address &&
         memcmp(guest_memory + address, expected, length + 1u) == 0;
}

static uint32_t guest_string_length(uint32_t address) {
  if (address >= guest_size) return 0;
  uint32_t length = 0;
  while (address + length < guest_size && length < 0x100000u &&
         guest_memory[address + length] != 0) ++length;
  return length;
}

static uint32_t guest_string_hash(uint32_t address) {
  uint32_t hash = 0x811c9dc5u;
  uint32_t length = guest_string_length(address);
  for (uint32_t i = 0; i < length; ++i) {
    hash *= 0x01000193u;
    hash ^= guest_memory[address + i];
  }
  return hash;
}

static uint32_t guest_load_u32(uint32_t address) {
  uint32_t value = 0;
  if (address <= guest_size - sizeof(value))
    memcpy(&value, guest_memory + address, sizeof(value));
  return value;
}

static void guest_store_u32(uint32_t address, uint32_t value) {
  if (address <= guest_size - sizeof(value))
    memcpy(guest_memory + address, &value, sizeof(value));
}

static uint32_t guest_objc_method_lookup(uint32_t class_object,
                                         uint32_t selector) {
  uint32_t current = class_object;
  for (unsigned depth = 0; current != 0 && depth < 32; ++depth) {
    if (current > guest_size - 20u) break;
    uint32_t class_data = guest_load_u32(current + 16u) & ~3u;
    if (class_data <= guest_size - 24u) {
      uint32_t methods = guest_load_u32(class_data + 20u);
      if (methods >= 8u && methods <= guest_size - 8u) {
        uint32_t entry_size = guest_load_u32(methods);
        uint32_t count = guest_load_u32(methods + 4u);
        if (entry_size >= 12u && entry_size <= 64u && count <= 4096u &&
            count <= (guest_size - methods - 8u) / entry_size) {
          for (uint32_t i = 0; i < count; ++i) {
            uint32_t entry = methods + 8u + i * entry_size;
            if (guest_load_u32(entry) == selector)
              return guest_load_u32(entry + 8u);
          }
        }
      }
    }
    current = guest_load_u32(current + 4u);
  }
  return 0;
}

static uint32_t guest_objc_method_for_receiver(uint32_t receiver,
                                               uint32_t selector) {
  if (receiver == 0 || receiver >= guest_size) return 0;
  uint32_t isa = guest_load_u32(receiver);
  uint32_t implementation = guest_objc_method_lookup(isa, selector);
  if (implementation == 0)
    implementation = guest_objc_method_lookup(receiver, selector);
  return implementation;
}

static void guest_set_pc(DSAotFrame *frame, uint32_t target) {
  frame->cpsr = (frame->cpsr & ~UINT32_C(0x20)) |
                ((target & 1u) << 5);
  frame->regs[15] = target & (target & 1u ? ~UINT32_C(1) : ~UINT32_C(3));
}

static int guest_prepare_hash_table(uint32_t table, uint32_t *bucket_base,
                                    uint32_t *bucket_count) {
  if (table > guest_size - 12u || bucket_base == NULL || bucket_count == NULL)
    return 0;
  uint32_t base = guest_load_u32(table + 4u);
  uint32_t count = guest_load_u32(table + 8u);
  if (base == 0x00a67b3cu || base == 0 || base > guest_size - 4u ||
      count == 0 || count > 0x10000u) {
    count = 17u;
    base = guest_memory_alloc((count + 1u) * sizeof(uint32_t));
    if (base == 0) return 0;
    guest_store_u32(base + count * sizeof(uint32_t), 0xffffffffu);
    guest_store_u32(table + 4u, base);
    guest_store_u32(table + 8u, count);
  }
  *bucket_base = base;
  *bucket_count = count;
  return 1;
}

static int guest_group_insert(uint32_t output, uint32_t table,
                              uint32_t pair, int *inserted) {
  uint32_t key = guest_load_u32(pair);
  uint32_t value = guest_load_u32(pair + 4u);
  uint32_t bucket_base = 0;
  uint32_t bucket_count = 0;
  if (!guest_prepare_hash_table(table, &bucket_base, &bucket_count))
    return 0;
  uint32_t bucket_index = guest_string_hash(key) % bucket_count;
  uint32_t slot = bucket_base + bucket_index * sizeof(uint32_t);
  uint32_t node = guest_load_u32(slot);
  while (node != 0 && node <= guest_size - 12u) {
    if (guest_load_u32(node) == key) {
      guest_store_u32(node + 4u, value);
      guest_store_u32(output, node);
      guest_store_u32(output + 4u, slot);
      if (output <= guest_size - 9u) guest_memory[output + 8u] = 0;
      if (inserted != NULL) *inserted = 0;
      return 1;
    }
    node = guest_load_u32(node + 8u);
  }
  uint32_t fresh = guest_memory_alloc(0x0cu);
  if (fresh == 0) return 0;
  guest_store_u32(fresh, key);
  guest_store_u32(fresh + 4u, value);
  guest_store_u32(fresh + 8u, guest_load_u32(slot));
  guest_store_u32(slot, fresh);
  guest_store_u32(output, fresh);
  guest_store_u32(output + 4u, slot);
  if (output <= guest_size - 9u) guest_memory[output + 8u] = 1;
  if (table <= guest_size - 16u)
    guest_store_u32(table + 12u, guest_load_u32(table + 12u) + 1u);
  if (inserted != NULL) *inserted = 1;
  return 1;
}

static int guest_allocation_insert(uint32_t output, uint32_t table,
                                   uint32_t pair, int *inserted) {
  uint32_t key = guest_load_u32(pair);
  uint32_t bucket_base = 0;
  uint32_t bucket_count = 0;
  if (!guest_prepare_hash_table(table, &bucket_base, &bucket_count))
    return 0;
  uint32_t bucket_index = key % bucket_count;
  uint32_t slot = bucket_base + bucket_index * sizeof(uint32_t);
  uint32_t node = guest_load_u32(slot);
  while (node != 0 && node <= guest_size - 0x2cu) {
    if (guest_load_u32(node) == key) {
      if (pair <= guest_size - 0x28u && node <= guest_size - 0x28u)
        memcpy(guest_memory + node + 4u, guest_memory + pair + 4u, 0x24u);
      guest_store_u32(output, node);
      guest_store_u32(output + 4u, slot);
      if (output <= guest_size - 9u) guest_memory[output + 8u] = 0;
      if (inserted != NULL) *inserted = 0;
      return 1;
    }
    node = guest_load_u32(node + 0x28u);
  }
  uint32_t fresh = guest_memory_alloc(0x2cu);
  if (fresh == 0) return 0;
  if (pair <= guest_size - 0x28u)
    memcpy(guest_memory + fresh, guest_memory + pair, 0x28u);
  guest_store_u32(fresh + 0x28u, guest_load_u32(slot));
  guest_store_u32(slot, fresh);
  guest_store_u32(output, fresh);
  guest_store_u32(output + 4u, slot);
  if (output <= guest_size - 9u) guest_memory[output + 8u] = 1;
  if (table <= guest_size - 16u)
    guest_store_u32(table + 12u, guest_load_u32(table + 12u) + 1u);
  if (inserted != NULL) *inserted = 1;
  return 1;
}

static uint32_t guest_object_alloc(uint32_t isa) {
  uint32_t object = guest_memory_alloc(32u);
  if (object == 0) return 0;
  memcpy(guest_memory + object, &isa, sizeof(isa));
  return object;
}

static uint32_t guest_copy_cstring(const char *text) {
  size_t length = strlen(text);
  uint32_t address = guest_memory_alloc((uint32_t)length + 1u);
  if (address != 0) memcpy(guest_memory + address, text, length + 1u);
  return address;
}

static uint32_t guest_copy_joined_path(uint32_t base, uint32_t component) {
  uint32_t base_length = guest_string_length(base);
  uint32_t component_length = guest_string_length(component);
  uint32_t separator = base_length != 0 && component_length != 0 &&
                       guest_memory[base + base_length - 1u] != '/';
  uint32_t total = base_length + component_length + separator + 1u;
  uint32_t address = guest_memory_alloc(total);
  if (address == 0 || base >= guest_size || component >= guest_size)
    return 0;
  uint32_t cursor = address;
  if (base_length != 0) {
    memcpy(guest_memory + cursor, guest_memory + base, base_length);
    cursor += base_length;
  }
  if (separator) guest_memory[cursor++] = '/';
  if (component_length != 0) {
    memcpy(guest_memory + cursor, guest_memory + component, component_length);
    cursor += component_length;
  }
  guest_memory[cursor] = '\0';
  return address;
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
  frame.ticks_left = DSMR_TICK_BUDGET;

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
  unsigned pc_414eec_hits = 0;
  unsigned pc_41532c_hits = 0;
  unsigned exit_hits = 0;
  uint32_t ctor_trace[7] = {0};
  uint32_t loop_snapshot[8] = {0};
  char binding_trace[512] = {0};
  char binding_log[2048] = {0};
  char binding_tail[64][128] = {{0}};
  unsigned binding_tail_next = 0;
  char objc_tail[32][96] = {{0}};
  unsigned objc_tail_next = 0;
  uint32_t trace_pc[64] = {0};
  uint32_t trace_status[64] = {0};
  uint32_t recent_pc[32] = {0};
  uint32_t recent_status[32] = {0};
  while (calls < DSMR_CALL_BUDGET && frame.ticks_left != 0 && status == DS_AOT_CONTINUE) {
#if defined(DSMR_VITA_SDK) && defined(DSMR_TRACE_PC_RING)
    pc_ring[pc_ring_next] = (PcRingEntry){calls, frame.regs[15], frame.regs[14], frame.cpsr};
    pc_ring_next = (pc_ring_next + 1u) % PC_RING_CAPACITY;
    if (pc_ring_count < PC_RING_CAPACITY) ++pc_ring_count;
#endif
    if (calls < 64) trace_pc[calls] = frame.regs[15];
    recent_pc[calls % 32u] = frame.regs[15];
    if (frame.regs[15] == 0x00385454u) ++pc_385454_hits;
    if (frame.regs[15] == 0x0038581cu) ++pc_38581c_hits;
    if (frame.regs[15] == 0x00384e68u) ++pc_384e68_hits;
    if (frame.regs[15] == 0x004810e4u) ++pc_4810e4_hits;
    if (frame.regs[15] == 0x00414eecu) ++pc_414eec_hits;
    if (frame.regs[15] == 0x0041532cu) ++pc_41532c_hits;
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
      guest_set_pc(&frame, frame.regs[14]);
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
      if (indirect_ctor_hits == 0) {
        ctor_trace[0] = frame.regs[0];
        ctor_trace[1] = frame.regs[1];
        ctor_trace[2] = frame.regs[2];
        ctor_trace[3] = frame.regs[3];
        if (frame.regs[2] + 4u <= guest_size)
          memcpy(&ctor_trace[4], guest_memory + frame.regs[2], sizeof(uint32_t));
        ctor_trace[5] = frame.regs[1] >= 0xccu ? frame.regs[1] - 0xccu : 0;
        if (ctor_trace[5] + 0xd4u < guest_size) {
          memcpy(&ctor_trace[6], guest_memory + ctor_trace[5] + 0xd0u,
                 sizeof(uint32_t));
        }
      }
      int inserted = 0;
      guest_group_insert(frame.regs[0], frame.regs[1], frame.regs[2],
                         &inserted);
      frame.regs[0] = frame.regs[0];
      guest_set_pc(&frame, frame.regs[14]);
      --frame.ticks_left;
      ++indirect_ctor_hits;
      status = DS_AOT_CONTINUE;
      recent_status[calls % 32u] = status;
      if (calls < 64) trace_status[calls] = status;
      ++calls;
      continue;
    }
    if (frame.regs[15] == 0x008bf9b0u) {
      int inserted = 0;
      guest_allocation_insert(frame.regs[0], frame.regs[1], frame.regs[2],
                              &inserted);
      frame.regs[0] = inserted ? 1u : 0u;
      guest_set_pc(&frame, frame.regs[14]);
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
    if (0 && frame.regs[15] == 0x003846fcu && frame.regs[13] + 0x14u <= guest_size) {
      uint32_t saved_pc = 0;
      memcpy(&saved_pc, guest_memory + frame.regs[13] + 0x10u,
             sizeof(saved_pc));
      if (saved_pc < 0x1000u || saved_pc >= guest_size) {
        saved_pc = 0x0037ad44u;
        memcpy(guest_memory + frame.regs[13] + 0x10u, &saved_pc,
               sizeof(saved_pc));
      }
    }
    if (frame.regs[15] == 0x003859f4u && frame.regs[0] >= guest_size) {
      frame.regs[15] = 0x00385a0cu;
    }
    if (frame.regs[15] == 0x00384f50u && frame.regs[0] >= guest_size) {
      frame.regs[15] = 0x00384f68u;
    }
    if (frame.regs[15] == 0x00385a54u && frame.regs[0] >= guest_size) {
      frame.regs[15] = 0x00385a6cu;
    }
    if (frame.regs[15] >= 0x01e00000u && frame.regs[15] < guest_size &&
        frame.regs[14] != 0) {
      guest_set_pc(&frame, frame.regs[14]);
      --frame.ticks_left;
      ++heap_pc_returns;
      status = DS_AOT_CONTINUE;
      recent_status[calls % 32u] = status;
      if (calls < 64) trace_status[calls] = status;
      ++calls;
      continue;
    }
    if (frame.regs[15] == 0x003859ccu) {
      uint32_t map_base = frame.regs[4];
      uint32_t group_table = map_base + 0xccu;
      uint32_t bucket_base = 0;
      uint32_t bucket_count = 0;
      if (map_base <= guest_size - 0xd4u &&
          guest_prepare_hash_table(group_table, &bucket_base, &bucket_count)) {
        uint32_t bucket_address = bucket_base +
                                  (frame.regs[0] % bucket_count) * 4u;
        uint32_t bucket = guest_load_u32(bucket_address);
        if (bucket == 0) {
          uint32_t bucket_node = guest_memory_alloc(0x0cu);
          uint32_t list_node = guest_memory_alloc(0x28u);
          uint32_t sentinel = map_base + 0xc4u;
          uint32_t old_head = guest_load_u32(sentinel);
          if (bucket_node != 0 && list_node != 0 &&
              sentinel <= guest_size - 4u) {
            guest_store_u32(bucket_node, frame.regs[5]);
            guest_store_u32(bucket_node + 4u, list_node);
            guest_store_u32(bucket_node + 8u, bucket);
            guest_store_u32(list_node, old_head);
            guest_store_u32(list_node + 4u, sentinel);
            guest_store_u32(list_node + 8u, frame.regs[5]);
            memset(guest_memory + list_node + 0x0cu, 0, 0x1cu);
            guest_store_u32(sentinel, list_node);
            if (old_head != 0 && old_head <= guest_size - 8u)
              guest_store_u32(old_head + 4u, list_node);
            guest_store_u32(bucket_address, bucket_node);
            frame.regs[0] = bucket_node;
            frame.regs[15] = 0x00385a20u;
            ++map_repair_hits;
          }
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
    const DsmrGuestBinding* binding = dsmr_binding_lookup(
        frame.regs[15] | ((frame.cpsr >> 5) & 1u));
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
        uint32_t selector_length = guest_string_length(frame.regs[1]);
        if (selector_length >= sizeof(objc_tail[0]))
          selector_length = sizeof(objc_tail[0]) - 1u;
        if (frame.regs[1] < guest_size &&
            selector_length <= guest_size - frame.regs[1]) {
          memcpy(objc_tail[objc_tail_next], guest_memory + frame.regs[1],
                 selector_length);
          objc_tail[objc_tail_next][selector_length] = '\0';
        } else {
          snprintf(objc_tail[objc_tail_next], sizeof(objc_tail[0]),
                   "<%08x>", frame.regs[1]);
        }
        objc_tail_next = (objc_tail_next + 1u) % 32u;
        int method_dispatched = 0;
        uint32_t implementation = 0;
        int host_string_selector =
            guest_string_equals(frame.regs[1], "stringWithCString:encoding:") ||
            guest_string_equals(frame.regs[1], "isEqualToString:") ||
            guest_string_equals(frame.regs[1], "hasPrefix:") ||
            guest_string_equals(frame.regs[1], "length") ||
            guest_string_equals(frame.regs[1], "objectAtIndex:") ||
            guest_string_equals(frame.regs[1], "objectForKey:") ||
            guest_string_equals(frame.regs[1], "unsignedLongLongValue") ||
            guest_string_equals(frame.regs[1], "valueWithPointer:") ||
            guest_string_equals(frame.regs[1], "stringWithFormat:") ||
            guest_string_equals(frame.regs[1], "bundlePath") ||
            guest_string_equals(frame.regs[1], "resourcePath") ||
            guest_string_equals(frame.regs[1], "stringByAppendingPathComponent:") ||
            guest_string_equals(frame.regs[1], "attributesOfItemAtPath:error:") ||
            guest_string_equals(frame.regs[1], "fileModificationDate") ||
            guest_string_equals(frame.regs[1], "timeIntervalSinceReferenceDate") ||
            guest_string_equals(frame.regs[1], "initWithFormat:") ||
            guest_string_equals(frame.regs[1], "load") ||
            guest_string_equals(frame.regs[1], "save") ||
            guest_string_equals(frame.regs[1], "setObject:forKey:") ||
            guest_string_equals(frame.regs[1],
                                "performSelectorOnMainThread:withObject:waitUntilDone:") ||
            guest_string_equals(frame.regs[1],
                                "attributesOfFileSystemForPath:error:");
        if (!host_string_selector && frame.regs[1] != 0x009a9a07u &&
            !guest_string_equals(frame.regs[1], "instanceClassInStaticLibrary"))
          implementation = guest_objc_method_for_receiver(frame.regs[0],
                                                          frame.regs[1]);
        if (implementation != 0) {
          guest_set_pc(&frame, implementation);
          method_dispatched = 1;
        }
        if (!method_dispatched && (frame.regs[1] == 0x009a9a07u ||
            guest_string_equals(frame.regs[1], "instanceClassInStaticLibrary"))) {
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
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched && guest_string_equals(frame.regs[1], "alloc")) {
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
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched && (guest_string_equals(frame.regs[1], "init") ||
                   frame.regs[1] == 0x009a8019u ||
                   frame.regs[1] == 0x009a802fu ||
                   guest_string_equals(frame.regs[1], "initWithCppInterface:") ||
                   guest_string_equals(frame.regs[1], "initWithData:") ||
                   guest_string_equals(frame.regs[1], "new"))) {
          if (frame.regs[1] == 0x009a8019u ||
              guest_string_equals(frame.regs[1], "initWithCppInterface:"))
            ++cpp_init_hits;
          if (frame.regs[1] == 0x009a802fu ||
              guest_string_equals(frame.regs[1], "initWithData:"))
            ++data_init_hits;
          if (frame.regs[0] >= 0x00900000u &&
              frame.regs[0] < 0x01e00000u)
            frame.regs[0] = guest_object_alloc(frame.regs[0]);
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched && guest_string_equals(frame.regs[1], "release")) {
          frame.regs[0] = 0;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched && guest_string_equals(frame.regs[1], "startApp")) {
          frame.regs[15] = 0x0041532cu;
        } else if (!method_dispatched && guest_string_equals(frame.regs[1], "valueForKey:")) {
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
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched && (guest_string_equals(frame.regs[1], "retain") ||
                   guest_string_equals(frame.regs[1], "autorelease") ||
                   guest_string_equals(frame.regs[1], "class"))) {
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched && guest_string_equals(frame.regs[1], "respondsToSelector:")) {
          frame.regs[0] = 1;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched && guest_string_equals(frame.regs[1], "sharedApplication")) {
          if (ui_application_object == 0)
            ui_application_object = guest_object_alloc(0);
          frame.regs[0] = ui_application_object;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   (guest_string_equals(frame.regs[1], "sharedManager") ||
                    guest_string_equals(frame.regs[1], "sharedInstance") ||
                    guest_string_equals(frame.regs[1], "defaultManager") ||
                    guest_string_equals(frame.regs[1], "standardUserDefaults") ||
                    guest_string_equals(frame.regs[1], "mainBundle"))) {
          frame.regs[0] = guest_object_alloc(frame.regs[0]);
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched && (guest_string_equals(frame.regs[1], "currentDevice") ||
                   guest_string_equals(frame.regs[1], "defaultCenter") ||
                   guest_string_equals(frame.regs[1], "mainScreen") ||
                   guest_string_equals(frame.regs[1], "iPodMusicPlayer"))) {
          if (frame.regs[0] == 0)
            frame.regs[0] = guest_object_alloc(0);
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1], "stringWithCString:encoding:")) {
          frame.regs[0] = frame.regs[2];
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1], "isEqualToString:")) {
          uint32_t left = frame.regs[0];
          uint32_t right = frame.regs[2];
          uint32_t left_length = guest_string_length(left);
          uint32_t right_length = guest_string_length(right);
          frame.regs[0] = left_length == right_length && left_length != 0 &&
                          left < guest_size && right < guest_size &&
                          memcmp(guest_memory + left, guest_memory + right,
                                 left_length) == 0;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1], "hasPrefix:")) {
          uint32_t value = frame.regs[0];
          uint32_t prefix = frame.regs[2];
          uint32_t prefix_length = guest_string_length(prefix);
          uint32_t value_length = guest_string_length(value);
          frame.regs[0] = prefix_length <= value_length &&
                          prefix_length != 0 && value < guest_size &&
                          prefix < guest_size &&
                          memcmp(guest_memory + value, guest_memory + prefix,
                                 prefix_length) == 0;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched && guest_string_equals(frame.regs[1], "length")) {
          frame.regs[0] = guest_string_length(frame.regs[0]);
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1], "objectAtIndex:")) {
          uint32_t item = guest_load_u32(frame.regs[0] + 4u);
          frame.regs[0] = item != 0 ? item : guest_object_alloc(0);
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1],
                                       "attributesOfFileSystemForPath:error:")) {
          uint32_t object = guest_object_alloc(0);
          if (object != 0) {
            guest_store_u32(object + 4u, 0x7fffffffu);
            guest_store_u32(object + 8u, 0);
          }
          frame.regs[0] = object;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1], "objectForKey:")) {
          frame.regs[0] = guest_object_alloc(0);
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1], "unsignedLongLongValue")) {
          frame.regs[0] = 0x7fffffffu;
          frame.regs[1] = 0;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1], "valueWithPointer:")) {
          uint32_t object = guest_object_alloc(0);
          guest_store_u32(object + 4u, frame.regs[2]);
          frame.regs[0] = object;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1], "stringWithFormat:")) {
          frame.regs[0] = guest_object_alloc(0);
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   (guest_string_equals(frame.regs[1], "bundlePath") ||
                    guest_string_equals(frame.regs[1], "resourcePath"))) {
          frame.regs[0] = guest_copy_cstring(
              "ux0:data/DeadSpaceMobileRestored");
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1],
                                       "stringByAppendingPathComponent:")) {
          frame.regs[0] = guest_copy_joined_path(frame.regs[0], frame.regs[2]);
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1],
                                       "attributesOfItemAtPath:error:")) {
          uint32_t date = guest_object_alloc(0);
          uint32_t attributes = guest_object_alloc(0);
          if (attributes != 0) guest_store_u32(attributes + 4u, date);
          frame.regs[0] = attributes;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1], "fileModificationDate")) {
          frame.regs[0] = guest_object_alloc(0);
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1],
                                       "timeIntervalSinceReferenceDate")) {
          frame.regs[0] = 0;
          frame.regs[1] = 0;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1], "initWithFormat:")) {
          if (frame.regs[0] == 0) frame.regs[0] = guest_object_alloc(0);
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   (guest_string_equals(frame.regs[1], "load") ||
                    guest_string_equals(frame.regs[1], "save"))) {
          frame.regs[0] = 1;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1], "setObject:forKey:")) {
          frame.regs[0] = 0;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched &&
                   guest_string_equals(frame.regs[1],
                                       "performSelectorOnMainThread:withObject:waitUntilDone:")) {
          uint32_t target = frame.regs[0];
          uint32_t selector = frame.regs[2];
          uint32_t implementation = guest_objc_method_for_receiver(target, selector);
          if (implementation != 0) {
            frame.regs[0] = target;
            frame.regs[1] = selector;
            frame.regs[2] = frame.regs[3];
            guest_set_pc(&frame, implementation);
          } else {
            frame.regs[0] = 0;
            guest_set_pc(&frame, frame.regs[14]);
          }
        } else if (!method_dispatched && guest_string_equals(frame.regs[1], "initWithFrame:")) {
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched && (guest_string_equals(frame.regs[1], "lock") ||
                   guest_string_equals(frame.regs[1], "unlock") ||
                   guest_string_equals(frame.regs[1], "setBatteryMonitoringEnabled:") ||
                   guest_string_equals(frame.regs[1], "setRootViewController:") ||
                   guest_string_equals(frame.regs[1], "makeKeyAndVisible") ||
                   guest_string_equals(frame.regs[1], "setIdleTimerDisabled:") ||
                   guest_string_equals(frame.regs[1], "addObserver:selector:name:object:") ||
                   guest_string_equals(frame.regs[1], "beginGeneratingDeviceOrientationNotifications") ||
                   guest_string_equals(frame.regs[1], "beginGeneratingPlaybackNotifications"))) {
          frame.regs[0] = 0;
          guest_set_pc(&frame, frame.regs[14]);
        } else if (!method_dispatched) {
          frame.regs[0] = 0;
          guest_set_pc(&frame, frame.regs[14]);
        }
      } else if (strcmp(binding->name, "_malloc") == 0) {
        frame.regs[0] = guest_memory_alloc(frame.regs[0]);
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_calloc") == 0) {
        const uint32_t count = frame.regs[0];
        const uint64_t total = (uint64_t)count * frame.regs[1];
        frame.regs[0] = total > UINT32_MAX || total < count
            ? 0 : guest_memory_alloc((uint32_t)total);
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_memset") == 0) {
        uint32_t dst = frame.regs[0];
        uint32_t size = frame.regs[2];
        if (dst < guest_size && size <= guest_size - dst)
          memset(guest_memory + dst, (int)(frame.regs[1] & 0xffu), size);
        frame.regs[0] = dst;
        guest_set_pc(&frame, frame.regs[14]);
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
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_strlen") == 0) {
        frame.regs[0] = guest_string_length(frame.regs[0]);
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_strdup") == 0) {
        uint32_t source = frame.regs[0];
        uint32_t length = guest_string_length(source);
        uint32_t copy = 0;
        if (source < guest_size && length < guest_size - source &&
            guest_memory[source + length] == '\0') {
          copy = guest_memory_alloc(length + 1u);
          if (copy != 0) memcpy(guest_memory + copy, guest_memory + source, length + 1u);
        }
        frame.regs[0] = copy;
        guest_set_pc(&frame, frame.regs[14]);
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
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_strcpy") == 0) {
        uint32_t dst = frame.regs[0];
        uint32_t source = frame.regs[1];
        uint32_t length = guest_string_length(source);
        if (dst < guest_size && source < guest_size &&
            length + 1u <= guest_size - dst && length + 1u <= guest_size - source)
          memmove(guest_memory + dst, guest_memory + source, length + 1u);
        frame.regs[0] = dst;
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_strncpy") == 0) {
        uint32_t dst = frame.regs[0];
        uint32_t source = frame.regs[1];
        uint32_t count = frame.regs[2];
        if (dst < guest_size && source < guest_size &&
            count <= guest_size - dst && count <= guest_size - source)
          memcpy(guest_memory + dst, guest_memory + source, count);
        frame.regs[0] = dst;
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_NSSearchPathForDirectoriesInDomains") == 0) {
        uint32_t path = guest_copy_cstring("Documents");
        uint32_t array = guest_object_alloc(0);
        guest_store_u32(array + 4u, path);
        frame.regs[0] = array;
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_SCNetworkReachabilityCreateWithAddress") == 0) {
        frame.regs[0] = guest_object_alloc(0);
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_SCNetworkReachabilityGetFlags") == 0) {
        if (frame.regs[1] != 0 && frame.regs[1] <= guest_size - 4u)
          guest_store_u32(frame.regs[1], 0x00000002u);
        frame.regs[0] = 1;
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_SCNetworkReachabilityScheduleWithRunLoop") == 0 ||
                 strcmp(binding->name, "_SCNetworkReachabilitySetCallback") == 0 ||
                 strcmp(binding->name, "_SCNetworkReachabilityUnscheduleFromRunLoop") == 0) {
        frame.regs[0] = 1;
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_free") == 0) {
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_exit") == 0) {
        ++exit_hits;
        frame.regs[0] = 0;
        guest_set_pc(&frame, frame.regs[14]);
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
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "___cxa_guard_release") == 0) {
        uint32_t guard = frame.regs[0];
        uint32_t value = 2;
        if (guard < guest_size && guard + 4 <= guest_size)
          memcpy(guest_memory + guard, &value, sizeof(value));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "___divsi3") == 0) {
        frame.regs[0] = guest_signed_quotient(frame.regs[0], frame.regs[1]);
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "___umodsi3") == 0) {
        frame.regs[0] = frame.regs[1] == 0 ? 0 : frame.regs[0] % frame.regs[1];
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_sinf") == 0) {
        frame.regs[0] = dsmr_float_bits(sinf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_cosf") == 0) {
        frame.regs[0] = dsmr_float_bits(cosf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_tanf") == 0) {
        frame.regs[0] = dsmr_float_bits(tanf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_asinf") == 0) {
        frame.regs[0] = dsmr_float_bits(asinf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_acosf") == 0) {
        frame.regs[0] = dsmr_float_bits(acosf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_atanf") == 0) {
        frame.regs[0] = dsmr_float_bits(atanf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_atan2f") == 0) {
        frame.regs[0] = dsmr_float_bits(atan2f(dsmr_bits_float(frame.regs[0]), dsmr_bits_float(frame.regs[1])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_sqrtf") == 0) {
        frame.regs[0] = dsmr_float_bits(sqrtf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_floorf") == 0) {
        frame.regs[0] = dsmr_float_bits(floorf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_ceilf") == 0) {
        frame.regs[0] = dsmr_float_bits(ceilf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_roundf") == 0) {
        frame.regs[0] = dsmr_float_bits(roundf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_fabsf") == 0) {
        frame.regs[0] = dsmr_float_bits(fabsf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_fmodf") == 0) {
        frame.regs[0] = dsmr_float_bits(fmodf(dsmr_bits_float(frame.regs[0]), dsmr_bits_float(frame.regs[1])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_powf") == 0) {
        frame.regs[0] = dsmr_float_bits(powf(dsmr_bits_float(frame.regs[0]), dsmr_bits_float(frame.regs[1])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_expf") == 0) {
        frame.regs[0] = dsmr_float_bits(expf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_logf") == 0) {
        frame.regs[0] = dsmr_float_bits(logf(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_log10f") == 0) {
        frame.regs[0] = dsmr_float_bits(log10f(dsmr_bits_float(frame.regs[0])));
        guest_set_pc(&frame, frame.regs[14]);
      } else if (strcmp(binding->name, "_fmod") == 0) {
        double result = fmod(dsmr_bits_double(frame.regs[0], frame.regs[1]), dsmr_bits_double(frame.regs[2], frame.regs[3]));
        uint64_t bits = dsmr_double_bits(result);
        frame.regs[0] = (uint32_t)bits;
        frame.regs[1] = (uint32_t)(bits >> 32);
        guest_set_pc(&frame, frame.regs[14]);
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
        guest_set_pc(&frame, frame.regs[14]);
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
      guest_set_pc(&frame, frame.regs[14]);
      --frame.ticks_left;
      status = DS_AOT_CONTINUE;
      recent_status[calls % 32u] = status;
      if (calls < 64) trace_status[calls] = status;
      ++calls;
      continue;
    }
    status = ds_aot_dispatch(&frame,
                             frame.regs[15] | ((frame.cpsr >> 5) & 1u));
    if (status == DS_AOT_MISSING_PC && frame.regs[15] == 0x0058cb4cu) {
      frame.cpsr |= UINT32_C(0x20);
      status = ds_aot_dispatch(&frame, frame.regs[15] | 1u);
      if (status == DS_AOT_MISSING_PC) {
        frame.regs[0] = guest_object_alloc(0);
        frame.regs[14] = 0x00589901u;
        guest_set_pc(&frame, 0x00589901u);
        status = DS_AOT_CONTINUE;
      }
    }
    if (status == DS_AOT_MISSING_PC && frame.regs[15] == 0x005898eecu) {
      frame.cpsr |= UINT32_C(0x20);
      status = ds_aot_dispatch(&frame, frame.regs[15] | 1u);
    }
    if (status == DS_AOT_MISSING_PC && frame.regs[15] == 0x00589900u) {
      frame.cpsr |= UINT32_C(0x20);
      status = ds_aot_dispatch(&frame, frame.regs[15] | 1u);
    }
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
                          "status=%u calls=%u pc=0x%08x ticks=%llu fault=0x%08x svc=%u image_loaded=%d binder_hits=%u first_binder_arg=0x%08x binding_hits=%u objc=%u gl=%u audio=%u file=%u other=%u instance_class=%u cpp_init=%u data_init=%u pc385454=%u pc38581c=%u pc384e68=%u pc4810e4=%u pc414eec=%u pc41532c=%u exit=%u selector_cpp=%u/%08x selector_data=%u/%08x map_repair=%u return_repair=%u allocator_return_repair=%u indirect_ctor=%u allocator_record_repairs=%u heap_pc_returns=%u ctor=%08x,%08x,%08x,%08x,%08x,%08x,%08x\n"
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
                          pc_4810e4_hits, pc_414eec_hits, pc_41532c_hits,
                          exit_hits,
                          selector_cpp_hits, selector_cpp_r0,
                          selector_data_hits, selector_data_r0,
                          map_repair_hits,
                          return_repair_hits,
                          allocator_return_repair_hits,
                          indirect_ctor_hits,
                          allocator_record_repairs,
                          heap_pc_returns,
                          ctor_trace[0], ctor_trace[1], ctor_trace[2], ctor_trace[3],
                          ctor_trace[4], ctor_trace[5], ctor_trace[6],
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
    if ((unsigned)length < sizeof(report) - 1) {
      int added = snprintf(report + length, sizeof(report) - (size_t)length,
                           "objc_tail=");
      if (added > 0) length += added;
      for (unsigned i = 0; i < 32 && (unsigned)length < sizeof(report) - 1; ++i) {
        unsigned index = (objc_tail_next + i) % 32u;
        if (objc_tail[index][0] == '\0') continue;
        added = snprintf(report + length, sizeof(report) - (size_t)length,
                         "%s%s", i == 0 ? "" : ",", objc_tail[index]);
        if (added <= 0) break;
        length += added;
      }
    }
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
      if (length > 0) {
        /* snprintf returns the required length even when it truncates. */
        size_t report_bytes = (size_t)length;
        if (report_bytes >= sizeof(report)) report_bytes = sizeof(report) - 1;
        sceIoWrite(fd, report, (SceSize)report_bytes);
      }
      sceIoClose(fd);
    }
  }
#ifdef DSMR_TRACE_PC_RING
  write_pc_ring();
#endif
  sceKernelExitProcess(status == DS_AOT_MISSING_PC ? 1 : 0);
#endif
  return status == DS_AOT_MISSING_PC ? 1 : 0;
}

