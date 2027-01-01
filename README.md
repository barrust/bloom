# bloom

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](https://opensource.org/licenses/MIT)
[![GitHub release](https://img.shields.io/github/v/release/barrust/bloom.svg)](https://github.com/barrust/bloom/releases)
[![C/C++ CI](https://github.com/barrust/bloom/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/barrust/bloom/actions/workflows/ci.yml)
[![codecov](https://codecov.io/gh/barrust/bloom/branch/main/graph/badge.svg)](https://codecov.io/gh/barrust/bloom)

Bloom Filter implementation written in **C**

Bloom Filters are a probabilistic data structure that allows for the storage and
look up of elements. The data stored in a Bloom Filter is not retrievable. Once
data is 'inserted', data can be checked to see if it likely has been seen or if
it definitely has not. Bloom Filters guarantee a 0% False Negative rate with a
pre-selected false positive rate.

To use the library, copy the `src/bloom.h` and `src/bloom.c` files into your
project and include it where needed.

## License:
MIT 2015 - 2021


## Main Features:
* Set upper bound number of elements and desired false positive rate; the system
will determine number of hashes and number of bits required
* Custom hashing algorithms support
* Import and export either as file or as hex string
    * Keeps everything but the hashing algorithm
    * Hex can be used if needing to store as a string
    * File base can be loaded either on disk or into memory
* Ability to read Bloom Filter on disk instead of in memory if needed
* Add or check for presence in the filter by using either the string or hashes
    * Using hashes can be used to check many similar Bloom Filters while only
    needing to hash the string once
* Calculate current false positive rate
* Union and Intersection of Bloom Filters
* Calculate the Jaccard Index between two Bloom Filters
* **OpenMP** support for generation and lookup
    * Ensure the `bloom.c` file is compiled with `-fopenmp` along with the utilizing program
    * See [Thread safety](#thread-safety) for what can run at the same time


## Future Enhancements
* What would the difference between two Bloom Filters signify?


## Usage:
``` c
#include "bloom.h"

BloomFilter bf;
/*  elements = 10;
    false positive rate = 5% */
bloom_filter_init(&bf, 10, 0.05);
bloom_filter_add_string(&bf, "test");
if (bloom_filter_check_string(&bf, "test") == BLOOM_FAILURE) {
    printf("'test' is not in the Bloom Filter\n");
} else {
    printf("'test' is in the Bloom Filter\n");
}
if (bloom_filter_check_string(&bf, "blah") == BLOOM_FAILURE) {
    printf("'blah' is not in the Bloom Filter!\n");
} else {
    printf("'blah' is in th Bloom Filter\n");
}
bloom_filter_stats(&bf);
bloom_filter_destroy(&bf);
```

### User Defined Hash Function Example
This SHA-256 hash (OpenSSL 3, link with `-lcrypto`) gives the same hashes as
pyprobables' `default_sha256`. The library frees the returned array, and treats
`NULL` as a failure.

``` c
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <openssl/evp.h>
#include "bloom.h"

/* Each hash is the first 8 bytes of a digest read as a little-endian number, so
   it is the same on every platform; the first digest is of the string and each
   later one is of the digest before it */
static uint64_t* sha256_hash(int num_hashes, const char *str) {
    uint64_t *results = calloc(num_hashes, sizeof(uint64_t));
    unsigned char digest[32];
    if (results == NULL) {
        return NULL;
    }
    for (int i = 0; i < num_hashes; ++i) {
        const void *data = (i == 0) ? (const void *)str : (const void *)digest;
        size_t len = (i == 0) ? strlen(str) : sizeof(digest);
        if (EVP_Digest(data, len, digest, NULL, EVP_sha256(), NULL) != 1) {
            free(results);
            return NULL;
        }
        for (int b = 7; b >= 0; --b) {
            results[i] = (results[i] << 8) | digest[b];
        }
    }
    return results;
}

BloomFilter bf;
/*  elements = 10;
    false positive rate = 5%
    custom hashing algorithm = sha256_hash function */
bloom_filter_init_alt(&bf, 10, 0.05, &sha256_hash);
bloom_filter_add_string(&bf, "test");
if (bloom_filter_check_string(&bf, "test") == BLOOM_FAILURE) {
    printf("'test' is not in the Bloom Filter\n");
} else {
    printf("'test' is in the Bloom Filter\n");
}
if (bloom_filter_check_string(&bf, "blah") == BLOOM_FAILURE) {
    printf("'blah' is not in the Bloom Filter!\n");
} else {
    printf("'blah' is in th Bloom Filter\n");
}
bloom_filter_stats(&bf);
bloom_filter_destroy(&bf);
```

### pyprobables-compatible BLAKE2b Hash
pyprobables' `default_blake2b` is a faster alternative to the default hash there.
To share filters built with it, use this function as the hash function here
(OpenSSL 3, link with `-lcrypto`). Each 64-byte BLAKE2b digest gives 8 hashes, so
there is one digest per 8 hashes. Keys with a NUL byte cannot be passed as C
strings, so they cannot be matched.

``` c
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <openssl/evp.h>

/* The first digest is of the string and each later one is of the digest before
   it; the hashes are the digests read as little-endian 64-bit numbers */
static uint64_t* blake2b_hash(int num_hashes, const char *str) {
    uint64_t *results = calloc(num_hashes, sizeof(uint64_t));
    unsigned char digest[64];
    if (results == NULL) {
        return NULL;
    }
    for (int i = 0; i < num_hashes; ++i) {
        if (i % 8 == 0) {
            const void *data = (i == 0) ? (const void *)str : (const void *)digest;
            size_t len = (i == 0) ? strlen(str) : sizeof(digest);
            if (EVP_Digest(data, len, digest, NULL, EVP_blake2b512(), NULL) != 1) {
                free(results);
                return NULL;
            }
        }
        for (int b = 7; b >= 0; --b) {
            results[i] = (results[i] << 8) | digest[8 * (i % 8) + b];
        }
    }
    return results;
}

/* bloom_filter_init_alt(&bf, 10, 0.05, &blake2b_hash); or pass it to
   bloom_filter_import_alt() to read a filter exported by pyprobables */
```

## Thread safety

When `bloom.c` is compiled with OpenMP (`-fopenmp`), adding and checking need no
locking: setting a bit is a single atomic operation, so many threads can share
one filter, in memory or on disk.

* `bloom_filter_add_string`, `bloom_filter_add_string_alt`,
  `bloom_filter_check_string`, `bloom_filter_check_string_alt` and
  `bloom_filter_calculate_hashes` can be called from any number of threads at
  the same time on the same filter. A check that runs at the same time as the
  add of the same string may or may not see it; after the threads synchronize
  (for example, at the end of the parallel loop), every check finds it.
* Everything else (init, import, export, destroy, clear, union, intersect,
  `bloom_filter_set_elements_to_estimated`, `bloom_filter_set_hash_function`)
  must not run while other threads use that filter.
* Functions that read the whole filter (`bloom_filter_count_set_bits`,
  `bloom_filter_estimate_elements`, `bloom_filter_current_false_positive_rate`,
  `bloom_filter_jaccard_index`, `bloom_filter_stats`,
  `bloom_filter_export_hex_string`) can run alongside each other and alongside
  checks, but not while elements are being added.
* A custom hash function must itself be safe to call from several threads.
* Without OpenMP, the library does no locking at all: guard adds yourself.

``` c
#include <stdio.h>
#include "bloom.h"

int main(void) {
    BloomFilter bf;
    bloom_filter_init(&bf, 1000000, 0.01);
    long i;
    #pragma omp parallel for
    for (i = 0; i < 1000000; i++) {
        char key[32];
        snprintf(key, sizeof(key), "%ld", i);
        bloom_filter_add_string(&bf, key);  /* no lock needed */
    }
    bloom_filter_destroy(&bf);
    return 0;
}
```

## Required Compile Flags:
-lm

## Development

* `make test` builds the test suite and `make runtests` runs it (the tests use OpenSSL: link with `-lcrypto`)
* `make sanitize` builds the tests with AddressSanitizer and UndefinedBehaviorSanitizer (then `make runtests`)
* `make test-alloc` runs the allocation-failure tests: every allocation the library makes is made to fail in turn, under the sanitizers
* `make check-headers` checks that the public header compiles on its own
* `make bench` builds and runs the benchmarks in `./benchmarks`
* `make omp` builds the multi-threaded example in `./tests/bloom_multi_thread.c` with OpenMP


## Backward Compatible Hash Function
To use the older bloom filters (v1.8.2 or lower) that utilized the default hashing
algorithm, then change use the following code as the hash function:

``` c
/* NOTE: The caller will free the results */
static uint64_t* original_default_hash(unsigned int num_hashes, const char* str) {
    uint64_t *results = (uint64_t*)calloc(num_hashes, sizeof(uint64_t));
    char key[17] = {0}; // largest value is 7FFF,FFFF,FFFF,FFFF
    results[0] = __fnv_1a(str);
    for (unsigned int i = 1; i < num_hashes; ++i) {
        sprintf(key, "%" PRIx64 "", results[i-1]);
        results[i] = old_fnv_1a(key);
    }
    return results;
}

static uint64_t old_fnv_1a(const char* key) {
    // FNV-1a hash (http://www.isthe.com/chongo/tech/comp/fnv/)
    int i, len = strlen(key);
    uint64_t h = 14695981039346656073ULL; // FNV_OFFSET 64 bit
    for (i = 0; i < len; ++i){
            h = h ^ (unsigned char) key[i];
            h = h * 1099511628211ULL; // FNV_PRIME 64 bit
    }
    return h;
}
```

If using only older Bloom Filters, then you can update the // FNV_OFFSET 64 bit
to use `14695981039346656073ULL`
