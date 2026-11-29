#include "bench.h"
#include "../src/bloom.h"

#define NUM_KEYS   1000000
#define DISK_KEYS  200000
#define BIG_FILTER 20000000  /* estimated elements for the init / export tests (~24 MB) */
#define DISK_PATH  "./dist/bench_bloom.blm"
#define EXPORT_PATH "./dist/bench_bloom_export.blm"

static char** make_keys(int n, const char* prefix, int width) {
    char** keys = (char**)malloc(n * sizeof(char*));
    int i;
    for (i = 0; i < n; ++i) {
        keys[i] = (char*)malloc(width + 32);
        /* pad to `width` digits so key length can be varied */
        snprintf(keys[i], width + 32, "%s-%0*llu", prefix, width, (unsigned long long)bench_rand());
    }
    return keys;
}

static void free_keys(char** keys, int n) {
    int i;
    for (i = 0; i < n; ++i)
        free(keys[i]);
    free(keys);
}

int main(void) {
    printf("bloom\n");
    char** keys = make_keys(NUM_KEYS, "key", 8);
    char** missing = make_keys(NUM_KEYS, "missing", 8);
    char** long_keys = make_keys(NUM_KEYS / 4, "a-much-longer-key-prefix", 48);
    int i;

    /* 1% false positive rate: 7 hashes */
    BloomFilter bf;
    bloom_filter_init(&bf, NUM_KEYS, 0.01);
    BENCH("bloom_filter_add_string", NUM_KEYS,
          for (i = 0; i < NUM_KEYS; ++i) bench_sink += bloom_filter_add_string(&bf, keys[i]));
    BENCH("bloom_filter_check_string (present)", NUM_KEYS,
          for (i = 0; i < NUM_KEYS; ++i) bench_sink += bloom_filter_check_string(&bf, keys[i]));
    BENCH("bloom_filter_check_string (missing)", NUM_KEYS,
          for (i = 0; i < NUM_KEYS; ++i) bench_sink += bloom_filter_check_string(&bf, missing[i]));
    BENCH("bloom_filter_check_string (~72-char keys)", NUM_KEYS / 4,
          for (i = 0; i < NUM_KEYS / 4; ++i) bench_sink += bloom_filter_check_string(&bf, long_keys[i]));

    /* hashes computed once, reused for the _alt calls */
    uint64_t* h = NULL;
    BENCH("bloom_filter_calculate_hashes", NUM_KEYS,
          for (i = 0; i < NUM_KEYS; ++i) { h = bloom_filter_calculate_hashes(&bf, keys[i], bf.number_hashes); bench_sink += h[0]; free(h); });
    h = bloom_filter_calculate_hashes(&bf, keys[0], bf.number_hashes);
    BENCH("bloom_filter_check_string_alt (same hashes)", NUM_KEYS,
          for (i = 0; i < NUM_KEYS; ++i) bench_sink += bloom_filter_check_string_alt(&bf, h, bf.number_hashes));
    free(h);

    /* 0.01% false positive rate: 13 hashes */
    BloomFilter strict;
    bloom_filter_init(&strict, NUM_KEYS, 0.0001);
    BENCH("bloom_filter_add_string (13 hashes)", NUM_KEYS,
          for (i = 0; i < NUM_KEYS; ++i) bench_sink += bloom_filter_add_string(&strict, keys[i]));
    bloom_filter_destroy(&strict);

    BENCH("bloom_filter_count_set_bits", bf.bloom_length, bench_sink += bloom_filter_count_set_bits(&bf));
    BENCH("bloom_filter_estimate_elements", bf.bloom_length, bench_sink += bloom_filter_estimate_elements(&bf));

    BloomFilter other, res;
    bloom_filter_init(&other, NUM_KEYS, 0.01);
    bloom_filter_init(&res, NUM_KEYS, 0.01);
    for (i = 0; i < NUM_KEYS / 2; ++i)
        bloom_filter_add_string(&other, missing[i]);
    BENCH("bloom_filter_union", bf.bloom_length, bench_sink += bloom_filter_union(&res, &bf, &other));
    BENCH("bloom_filter_intersect", bf.bloom_length, bench_sink += bloom_filter_intersect(&res, &bf, &other));
    BENCH("bloom_filter_jaccard_index", bf.bloom_length, bench_sink += (unsigned long long)(1000 * bloom_filter_jaccard_index(&bf, &other)));
    bloom_filter_destroy(&other);
    bloom_filter_destroy(&res);

    char* hex = NULL;
    BENCH("bloom_filter_export_hex_string", bf.bloom_length, hex = bloom_filter_export_hex_string(&bf));
    BloomFilter imported;
    BENCH("bloom_filter_import_hex_string", bf.bloom_length, bench_sink += bloom_filter_import_hex_string(&imported, hex));
    bloom_filter_destroy(&imported);
    free(hex);

    BENCH("bloom_filter_export (file)", bf.bloom_length, bench_sink += bloom_filter_export(&bf, EXPORT_PATH));
    BENCH("bloom_filter_import (file)", bf.bloom_length, bench_sink += bloom_filter_import(&imported, EXPORT_PATH));
    bloom_filter_destroy(&imported);
    remove(EXPORT_PATH);
    bloom_filter_destroy(&bf);

    /* on disk */
    BloomFilter disk;
    BENCH("bloom_filter_init_on_disk (~24 MB)", BIG_FILTER, bench_sink += bloom_filter_init_on_disk(&disk, BIG_FILTER, 0.01, DISK_PATH));
    bloom_filter_destroy(&disk);
    remove(DISK_PATH);
    bloom_filter_init_on_disk(&disk, NUM_KEYS, 0.01, DISK_PATH);
    BENCH("bloom_filter_add_string (on disk)", DISK_KEYS,
          for (i = 0; i < DISK_KEYS; ++i) bench_sink += bloom_filter_add_string(&disk, keys[i]));
    BENCH("bloom_filter_check_string (on disk)", DISK_KEYS,
          for (i = 0; i < DISK_KEYS; ++i) bench_sink += bloom_filter_check_string(&disk, keys[i]));
    bloom_filter_destroy(&disk);
    remove(DISK_PATH);

    free_keys(keys, NUM_KEYS);
    free_keys(missing, NUM_KEYS);
    free_keys(long_keys, NUM_KEYS / 4);
    return 0;
}
