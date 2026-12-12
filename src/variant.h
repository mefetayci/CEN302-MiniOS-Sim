#ifndef MINIOS_VARIANT_H
#define MINIOS_VARIANT_H

#include <stdint.h>

uint32_t generator_next(uint32_t *state, uint32_t limit);
int run_variant(int argc, char **argv);

#endif
