#ifndef DSMR_VITA_BINDINGS_H
#define DSMR_VITA_BINDINGS_H

#include <stdint.h>

typedef struct DsmrGuestBinding {
  uint32_t pc;
  const char* name;
} DsmrGuestBinding;

const DsmrGuestBinding* dsmr_binding_lookup(uint32_t pc);

#endif

