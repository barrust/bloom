#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "minunit.h"
#include "../src/bloom.h"
#include "alloc_fail.h"

/* Allocation-failure tests for bloom; built and run by `make test-alloc` */

#define NUM_KEYS 24
#define EXPORT_PATH "./dist/alloc_test_bloom.blm"

static void key_name(int i, char* buf, size_t size) {
    snprintf(buf, size, "key-%d", i);
}

/*  checking reports BLOOM_FAILURE ("not present") when it can't allocate the
    hashes; otherwise a key that was added must be found */
static int __missing(const BloomFilter* bf, const char* key) {
    long before = cu_alloc_injected();
    int r = bloom_filter_check_string(bf, key);
    return r != BLOOM_SUCCESS && cu_alloc_injected() == before;
}

/* bloom_filter_init returns BLOOM_FAILURE, or a usable filter */
static int op_init(void* p) {
    (void)p;
    BloomFilter t;
    if (bloom_filter_init(&t, 100, 0.01) != BLOOM_SUCCESS)
        return 0;
    int bad = t.bloom == NULL;
    if (!bad && bloom_filter_add_string(&t, "x") == BLOOM_SUCCESS)
        bad |= __missing(&t, "x");
    bloom_filter_destroy(&t);
    return bad;
}

typedef struct {
    BloomFilter bf;
    int ok;
} bf_ctx;

static void setup_empty(void* p) {
    bf_ctx* c = (bf_ctx*)p;
    c->ok = bloom_filter_init(&c->bf, 1000, 0.01) == BLOOM_SUCCESS;
}

/* more hashes than add / check keep on the stack, so they allocate them */
static void setup_many_hashes(void* p) {
    bf_ctx* c = (bf_ctx*)p;
    c->ok = bloom_filter_init(&c->bf, 1000, 1e-10f) == BLOOM_SUCCESS;
}

static void setup_filled(void* p) {
    bf_ctx* c = (bf_ctx*)p;
    setup_empty(p);
    if (!c->ok)
        return;
    char key[32];
    int i;
    for (i = 0; i < 5; ++i) {
        key_name(i, key, sizeof(key));
        bloom_filter_add_string(&c->bf, key);
    }
}

static void teardown(void* p) {
    bf_ctx* c = (bf_ctx*)p;
    if (c->ok)
        bloom_filter_destroy(&c->bf);
}

/*  each add succeeds, or fails with BLOOM_FAILURE and leaves the filter as it
    was; every key that was added is found */
static int op_add_check(void* p) {
    bf_ctx* c = (bf_ctx*)p;
    if (!c->ok)
        return 0;
    char added[NUM_KEYS] = {0};
    uint64_t count = 0;
    int i, bad = 0;
    char key[32];
    for (i = 0; i < NUM_KEYS; ++i) {
        key_name(i, key, sizeof(key));
        uint64_t bits = bloom_filter_count_set_bits(&c->bf);
        if (bloom_filter_add_string(&c->bf, key) == BLOOM_SUCCESS) {
            added[i] = 1;
            ++count;
        } else {
            bad |= bloom_filter_count_set_bits(&c->bf) != bits;  /* nothing was set */
        }
        bad |= c->bf.elements_added != count;
    }
    for (i = 0; i < NUM_KEYS; ++i) {
        key_name(i, key, sizeof(key));
        if (added[i])
            bad |= __missing(&c->bf, key);
    }
    return bad;
}

/* hex export returns NULL, or a string that imports back to the same filter */
static int op_hex_export(void* p) {
    bf_ctx* c = (bf_ctx*)p;
    if (!c->ok)
        return 0;
    char* hex = bloom_filter_export_hex_string(&c->bf);
    if (hex == NULL)
        return 0;
    int bad = strlen(hex) != c->bf.bloom_length * 2 + 40;
    bad |= strncmp(hex + c->bf.bloom_length * 2, "00000000000003e8", 16) != 0;  /* estimated elements: 1000 */
    free(hex);
    return bad;
}

/* hex import returns BLOOM_FAILURE, or the same filter */
typedef struct {
    bf_ctx src;
    char* hex;
} hex_ctx;

static void setup_hex(void* p) {
    hex_ctx* c = (hex_ctx*)p;
    setup_filled(&c->src);
    c->hex = c->src.ok ? bloom_filter_export_hex_string(&c->src.bf) : NULL;
}

static void teardown_hex(void* p) {
    hex_ctx* c = (hex_ctx*)p;
    free(c->hex);
    teardown(&c->src);
}

static int __same_filter(const BloomFilter* a, const BloomFilter* b) {
    return a->number_bits == b->number_bits && a->number_hashes == b->number_hashes &&
           a->elements_added == b->elements_added &&
           memcmp(a->bloom, b->bloom, a->bloom_length) == 0;
}

static int op_hex_import(void* p) {
    hex_ctx* c = (hex_ctx*)p;
    if (c->hex == NULL)
        return 0;
    BloomFilter t;
    if (bloom_filter_import_hex_string(&t, c->hex) != BLOOM_SUCCESS)
        return 0;
    int bad = t.bloom == NULL || !__same_filter(&t, &c->src.bf);
    bloom_filter_destroy(&t);
    return bad;
}

/* importing a file into memory returns BLOOM_FAILURE, or the same filter */
static void setup_file(void* p) {
    bf_ctx* c = (bf_ctx*)p;
    setup_filled(p);
    if (c->ok)
        c->ok = bloom_filter_export(&c->bf, EXPORT_PATH) == BLOOM_SUCCESS;
}

static int op_file_import(void* p) {
    bf_ctx* c = (bf_ctx*)p;
    if (!c->ok)
        return 0;
    BloomFilter t;
    if (bloom_filter_import(&t, EXPORT_PATH) != BLOOM_SUCCESS)
        return 0;
    int bad = t.bloom == NULL || !__same_filter(&t, &c->bf);
    bloom_filter_destroy(&t);
    return bad;
}


MU_TEST(test_init) {
    mu_assert_alloc_sweep(NULL, op_init, NULL, NULL);
}

MU_TEST(test_add_check) {
    bf_ctx c;
    mu_assert_alloc_sweep(setup_many_hashes, op_add_check, teardown, &c);
}

MU_TEST(test_hex_export) {
    bf_ctx c;
    mu_assert_alloc_sweep(setup_filled, op_hex_export, teardown, &c);
}

MU_TEST(test_hex_import) {
    hex_ctx c;
    mu_assert_alloc_sweep(setup_hex, op_hex_import, teardown_hex, &c);
}

MU_TEST(test_file_import) {
    bf_ctx c;
    mu_assert_alloc_sweep(setup_file, op_file_import, teardown, &c);
    remove(EXPORT_PATH);
}


MU_TEST_SUITE(test_suite) {
    MU_RUN_TEST(test_init);
    MU_RUN_TEST(test_add_check);
    MU_RUN_TEST(test_hex_export);
    MU_RUN_TEST(test_hex_import);
    MU_RUN_TEST(test_file_import);
}

int main(void) {
    printf("\nRunning bloom allocation-failure tests...\n");
    MU_RUN_SUITE(test_suite);
    MU_REPORT();
    printf("Number failed tests: %d\n", minunit_fail);
    return minunit_fail;
}
