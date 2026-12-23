#include "banker.h"

#include <stddef.h>

bool resources_fit(const long long *claim, const long long *work, int resources)
{
    for (int r = 0; r < resources; ++r) {
        if (claim[r] > work[r]) {
            return false;
        }
    }
    return true;
}

int finish_sequence(int processes, int resources, const long long *need,
                    const long long *allocation, long long *work,
                    bool *finished, int *sequence)
{
    int count = 0;
    for (;;) {
        int next = 0;
        while (next < processes &&
               (finished[next] || !resources_fit(need + (size_t)next * resources, work, resources))) {
            ++next;
        }
        if (next == processes) {
            return count;
        }
        if (sequence != NULL) {
            sequence[count] = next;
        }
        ++count;
        finished[next] = true;
        for (int r = 0; r < resources; ++r) {
            work[r] += allocation[(size_t)next * resources + r];
        }
    }
}
