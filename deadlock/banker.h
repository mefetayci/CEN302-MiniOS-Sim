#ifndef MINIOS_BANKER_H
#define MINIOS_BANKER_H

#include <stdbool.h>

bool resources_fit(const long long *claim, const long long *work, int resources);

/* Caller marks excluded rows in finished and provides the copied Available vector in work. */
int finish_sequence(int processes, int resources, const long long *need,
                    const long long *allocation, long long *work,
                    bool *finished, int *sequence);

#endif
