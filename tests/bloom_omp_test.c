/*  OpenMP test: many threads add to and check one filter at the same time, in
    memory and on disk, then every added key must be found and the count (also
    the one stored in the file) must be exact. Built and run under
    ThreadSanitizer by `make test-tsan`, which also reports any data race. */
#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include "../src/bloom.h"

#define NUM_KEYS 30000
#define DISK_PATH "./dist/test_bloom_omp.blm"

static int run(const char* path) {
    BloomFilter bf;
    int r = path ? bloom_filter_init_on_disk(&bf, NUM_KEYS, 0.01, path) : bloom_filter_init(&bf, NUM_KEYS, 0.01);
    if (r != BLOOM_SUCCESS) {
        printf("init failed\n");
        return 1;
    }
    long i, missing = 0;
    /* adds racing checks of the same keys */
    #pragma omp parallel for schedule(dynamic, 64)
    for (i = 0; i < 2 * NUM_KEYS; ++i) {
        char key[32];
        snprintf(key, sizeof(key), "key-%ld", i / 2);
        if (i % 2 == 0)
            bloom_filter_add_string(&bf, key);
        else
            (void)bloom_filter_check_string(&bf, key);  /* may or may not see the add */
    }
    #pragma omp parallel for reduction(+:missing)
    for (i = 0; i < NUM_KEYS; ++i) {
        char key[32];
        snprintf(key, sizeof(key), "key-%ld", i);
        missing += bloom_filter_check_string(&bf, key) != BLOOM_SUCCESS;
    }
    uint64_t added = bf.elements_added;
    bloom_filter_destroy(&bf);
    int bad = missing != 0 || added != NUM_KEYS;
    uint64_t in_file = NUM_KEYS;
    if (path) {
        if (bloom_filter_import(&bf, path) != BLOOM_SUCCESS) {
            printf("import failed\n");
            return 1;
        }
        in_file = bf.elements_added;
        bloom_filter_destroy(&bf);
        bad |= in_file != NUM_KEYS;
        remove(path);
    }
    printf("%-8s missing=%ld elements_added=%" PRIu64 " in file=%" PRIu64 ": %s\n",
           path ? "on disk" : "memory", missing, added, in_file, bad ? "FAIL" : "ok");
    return bad;
}

int main(void) {
    int bad = run(NULL);
    bad |= run(DISK_PATH);
    return bad;
}
