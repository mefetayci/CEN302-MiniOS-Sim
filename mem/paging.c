#include "memory.h"
#include "../common/input.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { FIFO, LRU, OPT, LFU } PagePolicy;

typedef struct {
    uint64_t page;
    uint64_t offset;
    size_t next;
} Reference;

typedef struct {
    uint64_t page;
    size_t loaded;
    size_t last_used;
    size_t next;
    size_t use_count;
} Frame;

typedef struct {
    uint64_t page;
    size_t index;
} Position;

typedef struct {
    PagePolicy policy;
    size_t frame_count;
    uint64_t page_size;
    bool pages;
    bool trace;
    const char *path;
} PageOptions;

static int compare_positions(const void *left, const void *right)
{
    const Position *a = left;
    const Position *b = right;
    if (a->page != b->page) {
        return a->page < b->page ? -1 : 1;
    }
    return (a->index > b->index) - (a->index < b->index);
}

static bool index_next_uses(Reference *refs, size_t count)
{
    if (count > SIZE_MAX / sizeof(Position)) {
        return false;
    }
    Position *positions = malloc(count * sizeof *positions);
    if (positions == NULL) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        positions[i] = (Position){refs[i].page, i};
    }
    qsort(positions, count, sizeof *positions, compare_positions);
    for (size_t i = 1; i < count; ++i) {
        if (positions[i - 1].page == positions[i].page) {
            refs[positions[i - 1].index].next = positions[i].index;
        }
    }
    free(positions);
    return true;
}

static bool read_references(FILE *input, const PageOptions *options, Reference **refs, size_t *count)
{
    Fields fields = {0};
    size_t capacity = 0;
    int status;
    while ((status = read_fields(input, &fields)) > 0) {
        uint64_t number;
        if (fields.count != 1 || !read_uint(fields.words[0], 0, UINT64_MAX, &number)) {
            status = -1;
            break;
        }
        Reference *expanded = reserve_array(*refs, &capacity, sizeof **refs, *count + 1);
        if (expanded == NULL) {
            status = -1;
            break;
        }
        *refs = expanded;
        (*refs)[(*count)++] = (Reference){
            .page = options->pages ? number : number / options->page_size,
            .offset = options->pages ? 0 : number % options->page_size,
            .next = SIZE_MAX
        };
    }
    destroy_fields(&fields);
    return status == 0 && *count != 0;
}

static bool prefer_victim(const Frame *item, const Frame *victim, PagePolicy policy)
{
    switch (policy) {
        case FIFO:
            return item->loaded < victim->loaded;
        case LRU:
            return item->last_used < victim->last_used;
        case OPT:
            return item->next > victim->next || (item->next == victim->next && item->page < victim->page);
        case LFU:
            return item->use_count < victim->use_count ||
                   (item->use_count == victim->use_count && item->loaded < victim->loaded);
    }
    return false;
}

static void print_reference(const PageOptions *options, const Reference *reference, const Frame *frames,
                            size_t used, size_t slot, bool hit, bool replaced, uint64_t victim)
{
    if (options->trace) {
        printf("page=%" PRIu64 " %s victim=", reference->page, hit ? "HIT" : "FAULT");
        if (replaced) {
            printf("%" PRIu64, victim);
        } else {
            putchar('-');
        }
        fputs(" frames=[", stdout);
        for (size_t frame = 0; frame < options->frame_count; ++frame) {
            if (frame != 0) {
                putchar(' ');
            }
            if (frame < used) {
                printf("%" PRIu64, frames[frame].page);
            } else {
                putchar('-');
            }
        }
        putchar(']');
    }
    if (!options->pages) {
        uint64_t address = (uint64_t)slot * options->page_size + reference->offset;
        if (options->trace) {
            printf(" physical=%" PRIu64, address);
        } else {
            printf("page=%" PRIu64 " offset=%" PRIu64 " physical=%" PRIu64,
                   reference->page, reference->offset, address);
        }
    }
    if (options->trace || !options->pages) {
        putchar('\n');
    }
}

static bool simulate_pages(const PageOptions *options, Reference *refs, size_t count)
{
    size_t capacity = options->frame_count < count ? options->frame_count : count;
    Frame *frames = calloc(capacity, sizeof *frames);
    if (frames == NULL || (options->policy == OPT && !index_next_uses(refs, count))) {
        free(frames);
        return false;
    }
    size_t faults = 0;
    size_t used = 0;
    for (size_t i = 0; i < count; ++i) {
        size_t slot = 0;
        while (slot < used && frames[slot].page != refs[i].page) {
            ++slot;
        }
        bool hit = slot < used;
        bool replaced = false;
        uint64_t victim = 0;
        if (!hit) {
            ++faults;
            if (used < capacity) {
                ++used;
            } else {
                slot = 0;
                for (size_t j = 1; j < used; ++j) {
                    if (prefer_victim(&frames[j], &frames[slot], options->policy)) {
                        slot = j;
                    }
                }
                replaced = true;
                victim = frames[slot].page;
            }
            frames[slot] = (Frame){.page = refs[i].page, .loaded = i};
        }
        frames[slot].last_used = i;
        frames[slot].next = refs[i].next;
        ++frames[slot].use_count;
        print_reference(options, &refs[i], frames, used, slot, hit, replaced, victim);
    }
    printf("References: %zu\nPage faults: %zu\nHit ratio: %.2f%%\n",
           count, faults, 100.0 * (double)(count - faults) / (double)count);
    free(frames);
    return true;
}

static int parse_options(int argc, char **argv, PageOptions *options)
{
    const char *name = NULL;
    uint64_t frames = 0;
    if (argc < 6 || argv[argc - 1][0] == '-') {
        return 0;
    }
    options->path = argv[argc - 1];
    for (int i = 0; i < argc - 1; ++i) {
        if (strcmp(argv[i], "-a") == 0 && name == NULL && i + 1 < argc - 1) {
            name = argv[++i];
        } else if (strcmp(argv[i], "-f") == 0 && frames == 0 && i + 1 < argc - 1) {
            if (!read_uint(argv[++i], 1, SIZE_MAX, &frames)) {
                return 0;
            }
        } else if (strcmp(argv[i], "-p") == 0 && options->page_size == 0 && i + 1 < argc - 1) {
            if (!read_uint(argv[++i], 1, UINT64_MAX, &options->page_size)) {
                return 0;
            }
        } else if (strcmp(argv[i], "--pages") == 0 && !options->pages) {
            options->pages = true;
        } else if (strcmp(argv[i], "--trace") == 0 && !options->trace) {
            options->trace = true;
        } else {
            return 0;
        }
    }
    if (name == NULL || frames == 0 || options->pages == (options->page_size != 0)) {
        return 0;
    }
    if (!options->pages && frames - 1 > (UINT64_MAX - (options->page_size - 1)) / options->page_size) {
        return 0;
    }
    options->frame_count = (size_t)frames;

    if (strcmp(name, "clock") == 0) {
        return -1;
    }
    const char *const names[] = {"fifo", "lru", "opt", "lfu"};
    for (size_t policy = 0; policy < sizeof names / sizeof names[0]; ++policy) {
        if (strcmp(name, names[policy]) == 0) {
            options->policy = (PagePolicy)policy;
            return 1;
        }
    }
    return 0;
}

int run_paging(int argc, char **argv)
{
    PageOptions options = {0};
    int parsed = parse_options(argc, argv, &options);
    if (parsed <= 0) {
        if (parsed == -1) {
            puts("not implemented");
        } else {
            fputs("Usage: ./minios mem page -a fifo|lru|opt|lfu -f FRAMES {-p PAGE_SIZE|--pages} [--trace] FILE\n", stderr);
        }
        return 1;
    }
    FILE *input = fopen(options.path, "r");
    if (input == NULL) {
        fputs("Could not open reference input.\n", stderr);
        return 1;
    }
    Reference *refs = NULL;
    size_t count = 0;
    bool valid = read_references(input, &options, &refs, &count);
    fclose(input);
    bool success = valid && simulate_pages(&options, refs, count);
    free(refs);
    if (!success) {
        fputs(valid ? "Could not simulate paging.\n" : "Invalid or unreadable reference input.\n", stderr);
    }
    return success ? 0 : 1;
}
