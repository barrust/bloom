/*******************************************************************************
***
***     Author: Tyler Barrus
***     email:  barrust@gmail.com
***
***     Version: 1.9.1
***
***     License: MIT 2015
***
*******************************************************************************/

#include <stdlib.h>
#include <math.h>           /* pow, exp */
#include <stdio.h>          /* printf */
#include <string.h>         /* strlen */
#include <fcntl.h>          /* O_RDWR */
#include <sys/mman.h>       /* mmap, mummap */
#include <sys/types.h>      /* */
#include <sys/stat.h>       /* fstat */
#include <unistd.h>         /* close */
#include "bloom.h"

#define CHECK_BIT_CHAR(c, k)  ((c) & (1 << (k)))
#define CHECK_BIT(A, k)       (CHECK_BIT_CHAR(A[((k) / 8)], ((k) % 8)))
// #define set_bit(A,k)          (A[((k) / 8)] |=  (1 << ((k) % 8)))
// #define clear_bit(A,k)        (A[((k) / 8)] &= ~(1 << ((k) % 8)))

/* define some constant magic looking numbers */
#define CHAR_LEN 8
#define LOG_TWO_SQUARED  0.480453013918201388143813800   // 0.4804530143737792968750000
                                                        // 0.4804530143737792968750000
#define LOG_TWO 0.693147180559945286226764000

/* https://graphics.stanford.edu/~seander/bithacks.html#CountBitsSetTable */
#define B2(n) n,     n+1,     n+1,     n+2
#define B4(n) B2(n), B2(n+1), B2(n+1), B2(n+2)
#define B6(n) B4(n), B4(n+1), B4(n+1), B4(n+2)
static const unsigned char bits_set_table[256] = {B6(0), B6(1), B6(1), B6(2)};


/*******************************************************************************
***  PRIVATE FUNCTIONS
*******************************************************************************/
static uint64_t* __default_hash(int num_hashes, const char *str);
static void __default_hashes(const char *str, unsigned int num_hashes, uint64_t *out);
static uint64_t* __hashes(const BloomFilter *bf, const char *str, uint64_t *buf, unsigned int buf_len);
static void __reset(BloomFilter *bf);
static int __calculate_optimal_hashes(BloomFilter *bf);
static int __read_from_file(BloomFilter *bf, FILE *fp, short on_disk, const char *filename);
static int __write_to_file(const BloomFilter *bf, FILE *fp, short on_disk);
static void __update_elements_added_on_disk(BloomFilter *bf);
static int __sum_bits_set_char(unsigned char c);
static int __check_if_union_or_intersection_ok(const BloomFilter *res, const BloomFilter *bf1, const BloomFilter *bf2);


int bloom_filter_init_alt(BloomFilter *bf, uint64_t estimated_elements, float false_positive_rate, BloomHashFunction hash_function) {
    __reset(bf);  // a failed init leaves a filter that bloom_filter_destroy can take
    if(estimated_elements == 0 || false_positive_rate <= 0.0 || false_positive_rate >= 1.0) {
        return BLOOM_FAILURE;
    }
    bf->estimated_elements = estimated_elements;
    bf->false_positive_probability = false_positive_rate;
    if (__calculate_optimal_hashes(bf) != BLOOM_SUCCESS) {  // 0 hashes or too many bits
        return BLOOM_FAILURE;
    }
    bf->bloom = (unsigned char*)calloc(bf->bloom_length + 1, sizeof(char)); // pad to ensure no running off the end
    if (bf->bloom == NULL) {
        return BLOOM_FAILURE;
    }
    bf->elements_added = 0;
    bloom_filter_set_hash_function(bf, hash_function);
    bf->__is_on_disk = 0; // not on disk
    return BLOOM_SUCCESS;
}

int bloom_filter_init_on_disk_alt(BloomFilter *bf, uint64_t estimated_elements, float false_positive_rate, const char *filepath, BloomHashFunction hash_function) {
    __reset(bf);  // a failed init leaves a filter that bloom_filter_destroy can take
    if(estimated_elements == 0 || false_positive_rate <= 0.0 || false_positive_rate >= 1.0) {
        return BLOOM_FAILURE;
    }
    bf->estimated_elements = estimated_elements;
    bf->false_positive_probability = false_positive_rate;
    if (__calculate_optimal_hashes(bf) != BLOOM_SUCCESS) {  // 0 hashes or too many bits
        return BLOOM_FAILURE;
    }
    bf->elements_added = 0;
    FILE *fp;
    fp = fopen(filepath, "w+b");
    if (fp == NULL) {
        fprintf(stderr, "Can't open file %s!\n", filepath);
        return BLOOM_FAILURE;
    }
    int written = __write_to_file(bf, fp, 1);
    if (fclose(fp) != 0 || written != BLOOM_SUCCESS) {  // e.g. the disk is full
        fprintf(stderr, "Can't write file %s!\n", filepath);
        return BLOOM_FAILURE;
    }
    // slightly ineffecient to redo some of the calculations...
    return bloom_filter_import_on_disk_alt(bf, filepath, hash_function);
}

void bloom_filter_set_hash_function(BloomFilter *bf, BloomHashFunction hash_function) {
    bf->hash_function = (hash_function == NULL) ? __default_hash : hash_function;
}

int bloom_filter_destroy(BloomFilter *bf) {
    if (bf->__is_on_disk == 0) {
        free(bf->bloom);
    } else {
        fclose(bf->filepointer);
        munmap(bf->bloom, bf->__filesize);
    }
    bf->bloom = NULL;
    bf->filepointer = NULL;
    bf->elements_added = 0;
    bf->estimated_elements = 0;
    bf->false_positive_probability = 0;
    bf->number_hashes = 0;
    bf->number_bits = 0;
    bf->hash_function = NULL;
    bf->__is_on_disk = 0;
    bf->__filesize = 0;
    return BLOOM_SUCCESS;
}

int bloom_filter_clear(BloomFilter *bf) {
    for (unsigned long i = 0; i < bf->bloom_length; ++i) {
        bf->bloom[i] = 0;
    }
    bf->elements_added = 0;
    __update_elements_added_on_disk(bf);
    return BLOOM_SUCCESS;
}

void bloom_filter_stats(const BloomFilter *bf) {
    const char *is_on_disk = (bf->__is_on_disk == 0 ? "no" : "yes");
    uint64_t size_on_disk = bloom_filter_export_size(bf);

    printf("BloomFilter\n\
    bits: %" PRIu64 "\n\
    estimated elements: %" PRIu64 "\n\
    number hashes: %u\n\
    max false positive rate: %f\n\
    bloom length (8 bits): %lu\n\
    elements added: %" PRIu64 "\n\
    estimated elements added: %" PRIu64 "\n\
    current false positive rate: %f\n\
    export size (bytes): %" PRIu64 "\n\
    number bits set: %" PRIu64 "\n\
    is on disk: %s\n",
    bf->number_bits, bf->estimated_elements, bf->number_hashes,
    bf->false_positive_probability, bf->bloom_length, bf->elements_added,
    bloom_filter_estimate_elements(bf),
    bloom_filter_current_false_positive_rate(bf), size_on_disk,
    bloom_filter_count_set_bits(bf), is_on_disk);
}

/* hashes for most filters fit on the stack (1% false positives needs 7) */
#define STACK_HASHES 32

int bloom_filter_add_string(BloomFilter *bf, const char *str) {
    uint64_t buf[STACK_HASHES];
    uint64_t *hashes = __hashes(bf, str, buf, STACK_HASHES);
    if (hashes == NULL) {  // the hash function could not allocate the hashes
        return BLOOM_FAILURE;
    }
    int res = bloom_filter_add_string_alt(bf, hashes, bf->number_hashes);
    if (hashes != buf) {
        free(hashes);
    }
    return res;
}


int bloom_filter_check_string(const BloomFilter *bf, const char *str) {
    uint64_t buf[STACK_HASHES];
    uint64_t *hashes = __hashes(bf, str, buf, STACK_HASHES);
    if (hashes == NULL) {  // the hash function could not allocate the hashes
        return BLOOM_FAILURE;
    }
    int res = bloom_filter_check_string_alt(bf, hashes, bf->number_hashes);
    if (hashes != buf) {
        free(hashes);
    }
    return res;
}

uint64_t* bloom_filter_calculate_hashes(const BloomFilter *bf, const char *str, unsigned int number_hashes) {
    return bf->hash_function(number_hashes, str);
}

/* Add a string to a bloom filter using the defined hashes */
int bloom_filter_add_string_alt(BloomFilter *bf, const uint64_t *hashes, unsigned int number_hashes_passed) {
    if (number_hashes_passed < bf->number_hashes) {
        fprintf(stderr, "Error: not enough hashes passed in to correctly check!\n");
        return BLOOM_FAILURE;
    }

    for (unsigned int i = 0; i < bf->number_hashes; ++i) {
        unsigned long idx = (hashes[i] % bf->number_bits) / 8;
        int bit = (hashes[i] % bf->number_bits) % 8;

        #pragma omp atomic update
        bf->bloom[idx] |= (1 << bit); // set the bit
    }

    #pragma omp atomic update
    bf->elements_added++;
    __update_elements_added_on_disk(bf);
    return BLOOM_SUCCESS;
}

/* Check if a string is in the bloom filter using the passed hashes */
int bloom_filter_check_string_alt(const BloomFilter *bf, const uint64_t *hashes, unsigned int number_hashes_passed) {
    if (number_hashes_passed < bf->number_hashes) {
        fprintf(stderr, "Error: not enough hashes passed in to correctly check!\n");
        return BLOOM_FAILURE;
    }

    unsigned int i;
    int r = BLOOM_SUCCESS;
    for (i = 0; i < bf->number_hashes; ++i) {
        uint64_t k = hashes[i] % bf->number_bits;
        unsigned char byte;
        // OpenMP: adds set bits atomically, so read atomically too (relaxed:
        // a plain byte load; a check racing an add may or may not see it)
        #pragma omp atomic read
        byte = bf->bloom[k / 8];
        int tmp_check = CHECK_BIT_CHAR(byte, k % 8);
        if (tmp_check == 0) {
            r = BLOOM_FAILURE;
            break; // no need to continue checking
        }
    }
    return r;
}

float bloom_filter_current_false_positive_rate(const BloomFilter *bf) {
    // in floating point: the product of the hashes and elements added can be larger than an int
    double num = (double)bf->number_hashes * (double)bf->elements_added;
    double d = -num / (double)bf->number_bits;
    double e = exp(d);
    return (float)pow((1 - e), bf->number_hashes);
}

int bloom_filter_export(const BloomFilter *bf, const char *filepath) {
    if (bf->__is_on_disk == 1) {
        // an on-disk filter exported to its own file is already there; opening
        // that file for writing would truncate it while it is mapped
        struct stat target, own;
        if (stat(filepath, &target) == 0 && fstat(fileno(bf->filepointer), &own) == 0 &&
                target.st_dev == own.st_dev && target.st_ino == own.st_ino) {
            return fflush(bf->filepointer) == 0 ? BLOOM_SUCCESS : BLOOM_FAILURE;
        }
        // any other path: write it out like an in-memory filter (bf->bloom is the mapping)
    }
    FILE *fp;
    fp = fopen(filepath, "w+b");
    if (fp == NULL) {
        fprintf(stderr, "Can't open file %s!\n", filepath);
        return BLOOM_FAILURE;
    }
    int written = __write_to_file(bf, fp, 0);
    if (fclose(fp) != 0 || written != BLOOM_SUCCESS) {  // e.g. the disk is full
        fprintf(stderr, "Can't write file %s!\n", filepath);
        return BLOOM_FAILURE;
    }
    return BLOOM_SUCCESS;
}

int bloom_filter_import_alt(BloomFilter *bf, const char *filepath, BloomHashFunction hash_function) {
    __reset(bf);  // a failed import leaves a filter that bloom_filter_destroy can take
    FILE *fp;
    fp = fopen(filepath, "rb");  // only read: read-only files can be imported
    if (fp == NULL) {
        fprintf(stderr, "Can't open file %s!\n", filepath);
        return BLOOM_FAILURE;
    }
    int res = __read_from_file(bf, fp, 0, NULL);
    fclose(fp);
    if (res != BLOOM_SUCCESS) {
        fprintf(stderr, "Can't import file %s: not a valid bloom filter\n", filepath);
        return BLOOM_FAILURE;
    }
    bloom_filter_set_hash_function(bf, hash_function);
    bf->__is_on_disk = 0; // not on disk
    return BLOOM_SUCCESS;
}

int bloom_filter_import_on_disk_alt(BloomFilter *bf, const char *filepath, BloomHashFunction hash_function) {
    __reset(bf);  // a failed import leaves a filter that bloom_filter_destroy can take
    bf->filepointer = fopen(filepath, "r+b");
    if (bf->filepointer == NULL) {
        fprintf(stderr, "Can't open file %s!\n", filepath);
        return BLOOM_FAILURE;
    }
    if (__read_from_file(bf, bf->filepointer, 1, filepath) != BLOOM_SUCCESS) {
        fprintf(stderr, "Can't import file %s: not a valid bloom filter\n", filepath);
        fclose(bf->filepointer);
        bf->filepointer = NULL;
        return BLOOM_FAILURE;
    }
    // don't close the file pointer here...
    bloom_filter_set_hash_function(bf, hash_function);
    bf->__is_on_disk = 1; // on disk
    return BLOOM_SUCCESS;
}

char* bloom_filter_export_hex_string(const BloomFilter *bf) {
    uint64_t i, bytes = sizeof(uint64_t) * 2 + sizeof(float) + (bf->bloom_length);
    char* hex = (char*)calloc((bytes * 2 + 1), sizeof(char));
    if (hex == NULL) {  // out of memory
        return NULL;
    }
    static const char digits[] = "0123456789abcdef";
    for (i = 0; i < bf->bloom_length; ++i) {
        hex[i * 2] = digits[bf->bloom[i] >> 4];
        hex[i * 2 + 1] = digits[bf->bloom[i] & 0x0f];
    }
    i = bf->bloom_length * 2;
    sprintf(hex + i, "%016" PRIx64 "", bf->estimated_elements);
    i += 16; // 8 bytes * 2 for hex
    sprintf(hex + i, "%016" PRIx64 "", bf->elements_added);

    unsigned int ui;
    memcpy(&ui, &bf->false_positive_probability, sizeof (ui));
    i += 16; // 8 bytes * 2 for hex
    sprintf(hex + i, "%08x", ui);
    return hex;
}

/* value of a hex digit, or -1 */
static int __hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int bloom_filter_import_hex_string_alt(BloomFilter *bf, const char *hex, BloomHashFunction hash_function) {
    __reset(bf);  // a failed import leaves a filter that bloom_filter_destroy can take
    uint64_t len = strlen(hex);
    // the footer is 40 hex characters: estimated elements, elements added, and false positive rate
    if (len % 2 != 0 || len < 40) {
        fprintf(stderr, "Unable to parse; exiting\n");
        return BLOOM_FAILURE;
    }
    char fpr[9] = {0};
    char est_els[17] = {0};
    char ins_els[17] = {0};
    memcpy(fpr, hex + (len - 8), 8);
    memcpy(ins_els, hex + (len - 24), 16);
    memcpy(est_els, hex + (len - 40), 16);
    uint32_t t_fpr;

    bf->estimated_elements = strtoull(est_els, NULL, 16);
    bf->elements_added = strtoull(ins_els, NULL, 16);
    sscanf(fpr, "%x", &t_fpr);
    float f;
    memcpy(&f, &t_fpr, sizeof(float));
    bf->false_positive_probability = f;
    bloom_filter_set_hash_function(bf, hash_function);
    if (bf->estimated_elements == 0 || !(f > 0.0 && f < 1.0)) {
        fprintf(stderr, "Unable to parse; invalid estimated elements or false positive rate\n");
        return BLOOM_FAILURE;
    }

    if (__calculate_optimal_hashes(bf) != BLOOM_SUCCESS || len != bf->bloom_length * 2 + 40) {
        fprintf(stderr, "Unable to parse; the length does not match the bloom filter\n");
        return BLOOM_FAILURE;
    }
    bf->bloom = (unsigned char*)calloc(bf->bloom_length + 1, sizeof(char));  // pad
    if (bf->bloom == NULL) {
        return BLOOM_FAILURE;
    }
    bf->__is_on_disk = 0; // not on disk

    // decode by hand: calling sscanf per byte re-scanned the rest of the string
    // each time (quadratic: ~20 s for a 1 MB filter)
    uint64_t i;
    for (i = 0; i < bf->bloom_length; ++i) {
        int hi = __hex_value(hex[i * 2]), lo = __hex_value(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            fprintf(stderr, "Unable to parse; not a hex string\n");
            free(bf->bloom);
            bf->bloom = NULL;
            return BLOOM_FAILURE;
        }
        bf->bloom[i] = (unsigned char)((hi << 4) | lo);
    }
    return BLOOM_SUCCESS;
}

uint64_t bloom_filter_export_size(const BloomFilter *bf) {
    return (uint64_t)(bf->bloom_length * sizeof(unsigned char)) + (2 * sizeof(uint64_t)) + sizeof(float);
}

uint64_t bloom_filter_count_set_bits(const BloomFilter *bf) {
    uint64_t i, res = 0;
    for (i = 0; i < bf->bloom_length; ++i) {
        res += __sum_bits_set_char(bf->bloom[i]);
    }
    return res;
}

uint64_t bloom_filter_estimate_elements(const BloomFilter *bf) {
    return bloom_filter_estimate_elements_by_values(bf->number_bits, bloom_filter_count_set_bits(bf), bf->number_hashes);
}

uint64_t bloom_filter_estimate_elements_by_values(uint64_t m, uint64_t X, int k) {
    /* m = number bits; X = count of flipped bits; k = number hashes */
    if (X >= m) {
        return UINT64_MAX;  // every bit is set: log(0) is -inf, too many elements to estimate
    }
    double log_n = log(1 - ((double) X / (double) m));
    return (uint64_t)-(((double) m / k) * log_n);
}

int bloom_filter_union(BloomFilter *res, const BloomFilter *bf1, const BloomFilter *bf2) {
    // Ensure the bloom filters can be unioned
    if (__check_if_union_or_intersection_ok(res, bf1, bf2) == BLOOM_FAILURE) {
        return BLOOM_FAILURE;
    }
    uint64_t i;
    for (i = 0; i < bf1->bloom_length; ++i) {
        res->bloom[i] = bf1->bloom[i] | bf2->bloom[i];
    }
    bloom_filter_set_elements_to_estimated(res);
    return BLOOM_SUCCESS;
}

uint64_t bloom_filter_count_union_bits_set(const BloomFilter *bf1, const BloomFilter *bf2) {
    // Ensure the bloom filters can be unioned
    if (__check_if_union_or_intersection_ok(bf1, bf1, bf2) == BLOOM_FAILURE) {  // use bf1 as res
        return BLOOM_FAILURE;
    }
    uint64_t i, res = 0;
    for (i = 0; i < bf1->bloom_length; ++i) {
        res += __sum_bits_set_char(bf1->bloom[i] | bf2->bloom[i]);
    }
    return res;
}

int bloom_filter_intersect(BloomFilter *res, const BloomFilter *bf1, const BloomFilter *bf2) {
    // Ensure the bloom filters can be used in an intersection
    if (__check_if_union_or_intersection_ok(res, bf1, bf2) == BLOOM_FAILURE) {
        return BLOOM_FAILURE;
    }
    uint64_t i;
    for (i = 0; i < bf1->bloom_length; ++i) {
        res->bloom[i] = bf1->bloom[i] & bf2->bloom[i];
    }
    bloom_filter_set_elements_to_estimated(res);
    return BLOOM_SUCCESS;
}

void bloom_filter_set_elements_to_estimated(BloomFilter *bf) {
    bf->elements_added = bloom_filter_estimate_elements(bf);
    __update_elements_added_on_disk(bf);
}

uint64_t bloom_filter_count_intersection_bits_set(const BloomFilter *bf1, const BloomFilter *bf2) {
    // Ensure the bloom filters can be used in an intersection
    if (__check_if_union_or_intersection_ok(bf1, bf1, bf2) == BLOOM_FAILURE) {  // use bf1 as res
        return BLOOM_FAILURE;
    }
    uint64_t i, res = 0;
    for (i = 0; i < bf1->bloom_length; ++i) {
        res += __sum_bits_set_char(bf1->bloom[i] & bf2->bloom[i]);
    }
    return res;
}

float bloom_filter_jaccard_index(const BloomFilter *bf1, const BloomFilter *bf2) {
    // Ensure the bloom filters can be used in an intersection and union
    if (__check_if_union_or_intersection_ok(bf1, bf1, bf2) == BLOOM_FAILURE) {  // use bf1 as res
        return (float)BLOOM_FAILURE;
    }
    float set_union_bits = (float)bloom_filter_count_union_bits_set(bf1, bf2);
    if (set_union_bits == 0) {  // check for divide by 0 error
        return 1.0; // they must be both empty for this to occur and are therefore the same
    }
    return (float)bloom_filter_count_intersection_bits_set(bf1, bf2) / set_union_bits;
}

/*******************************************************************************
*    PRIVATE FUNCTIONS
*******************************************************************************/
/*  Size the filter from the estimated elements and false positive rate.
    NOTE: the arithmetic must stay as it is: exported files (also read and
    written by pyprobables) are only compatible if every version computes the
    same number of bits and hashes. Returns BLOOM_FAILURE for 0 hashes (a false
    positive rate above about 0.7, where every check would succeed) or a bit
    count that doesn't fit in 64 bits. */
static int __calculate_optimal_hashes(BloomFilter *bf) {
    // calc optimized values
    double n = (double)bf->estimated_elements;  // was a long: the same value for every estimate up to LONG_MAX
    float p = bf->false_positive_probability;
    double bits = ceil((-n * logl(p)) / LOG_TWO_SQUARED);  // AKA pow(log(2), 2);
    if (!(bits >= 1.0 && bits < 18446744073709551616.0)) {  // 2^64; also rejects NaN
        return BLOOM_FAILURE;
    }
    uint64_t m = (uint64_t)bits;
    double hashes = round(LOG_TWO * m / n);              // AKA log(2.0);
    if (!(hashes >= 1.0 && hashes <= 4294967295.0)) {    // at least 1, and fits an unsigned int
        return BLOOM_FAILURE;
    }
    // set paramenters
    bf->number_hashes = (unsigned int)hashes;
    bf->number_bits = m;
    bf->bloom_length = (unsigned long)ceil(m / (CHAR_LEN * 1.0));
    return BLOOM_SUCCESS;
}

/* Clear every field so a filter whose init / import failed can be destroyed */
static void __reset(BloomFilter *bf) {
    memset(bf, 0, sizeof(*bf));
}

static int __sum_bits_set_char(unsigned char c) {
    return bits_set_table[c];
}

static int __check_if_union_or_intersection_ok(const BloomFilter *res, const BloomFilter *bf1, const BloomFilter *bf2) {
    if (res->number_hashes != bf1->number_hashes || bf1->number_hashes != bf2->number_hashes) {
        return BLOOM_FAILURE;
    } else if (res->number_bits != bf1->number_bits || bf1->number_bits != bf2->number_bits) {
        return BLOOM_FAILURE;
    } else if (res->hash_function != bf1->hash_function || bf1->hash_function != bf2->hash_function) {
        return BLOOM_FAILURE;
    }
    return BLOOM_SUCCESS;
}

/* NOTE: this assumes that the file handler is open and ready to use;
   returns BLOOM_FAILURE if writing failed */
static int __write_to_file(const BloomFilter *bf, FILE *fp, short on_disk) {
    if (on_disk == 0) {
        fwrite(bf->bloom, bf->bloom_length, 1, fp);
    } else {
        // an empty filter: write the zero bits in blocks (not a byte at a time)
        static const unsigned char zeros[65536] = {0};
        uint64_t left = bf->bloom_length;
        while (left > 0 && !ferror(fp)) {
            size_t n = left < sizeof(zeros) ? (size_t)left : sizeof(zeros);
            fwrite(zeros, 1, n, fp);
            left -= n;
        }
    }
    fwrite(&bf->estimated_elements, sizeof(uint64_t), 1, fp);
    fwrite(&bf->elements_added, sizeof(uint64_t), 1, fp);
    fwrite(&bf->false_positive_probability, sizeof(float), 1, fp);
    return ferror(fp) ? BLOOM_FAILURE : BLOOM_SUCCESS;
}

/*  Read a filter from an open file: the bits, then the footer (estimated
    elements, elements added, false positive rate). The footer must be valid
    and the file exactly the size it describes. Returns BLOOM_FAILURE (with
    nothing allocated or mapped) otherwise.
    NOTE: this assumes that the file handler is open and ready to use */
static int __read_from_file(BloomFilter *bf, FILE *fp, short on_disk, const char *filename) {
    long footer = sizeof(uint64_t) * 2 + sizeof(float);
    if (fseek(fp, 0, SEEK_END) != 0) {
        return BLOOM_FAILURE;
    }
    long size = ftell(fp);
    if (size < footer || fseek(fp, -footer, SEEK_END) != 0) {
        return BLOOM_FAILURE;
    }
    if (fread(&bf->estimated_elements, sizeof(uint64_t), 1, fp) != 1 ||
            fread(&bf->elements_added, sizeof(uint64_t), 1, fp) != 1 ||
            fread(&bf->false_positive_probability, sizeof(float), 1, fp) != 1) {
        return BLOOM_FAILURE;
    }
    float p = bf->false_positive_probability;
    if (bf->estimated_elements == 0 || !(p > 0.0 && p < 1.0) || __calculate_optimal_hashes(bf) != BLOOM_SUCCESS) {
        return BLOOM_FAILURE;
    }
    if ((uint64_t)size != (uint64_t)bf->bloom_length + (uint64_t)footer) {  // truncated, or not this filter
        return BLOOM_FAILURE;
    }
    rewind(fp);
    if(on_disk == 0) {
        bf->bloom = (unsigned char*)calloc(bf->bloom_length + 1, sizeof(char));
        if (bf->bloom == NULL) {
            return BLOOM_FAILURE;
        }
        if (fread(bf->bloom, sizeof(char), bf->bloom_length, fp) != bf->bloom_length) {
            free(bf->bloom);
            bf->bloom = NULL;
            return BLOOM_FAILURE;
        }
    } else {
        struct stat buf;
        int fd = open(filename, O_RDWR);
        if (fd < 0) {
            return BLOOM_FAILURE;
        }
        if (fstat(fd, &buf) != 0 || (uint64_t)buf.st_size != (uint64_t)size) {
            close(fd);
            return BLOOM_FAILURE;
        }
        bf->__filesize = buf.st_size;
        void *map = mmap(NULL, bf->__filesize, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        close(fd);  // the mapping stays valid without the descriptor
        if (map == MAP_FAILED) {
            bf->__filesize = 0;
            return BLOOM_FAILURE;
        }
        bf->bloom = (unsigned char*)map;
    }
    return BLOOM_SUCCESS;
}

/*  Store the count in the file's footer (after the bits and the estimated
    elements). The footer is inside the mapping, so this is a memory write, not
    a seek + write system call per add.
    OpenMP: the count is read (atomically) and stored inside one critical
    section, so the last store always holds every increment made before it:
    each add increments before it gets here. */
static void __update_elements_added_on_disk(BloomFilter* bf) {
    if (bf->__is_on_disk == 1) { // only do this if it is on disk!
        unsigned char *footer = bf->bloom + bf->bloom_length + sizeof(uint64_t);
        #pragma omp critical (bloom_filter_critical_on_disk)
        {
            uint64_t count;
            #pragma omp atomic read
            count = bf->elements_added;
            memcpy(footer, &count, sizeof(count));  // may be unaligned
        }
    }
}

/*  FNV-1a (http://www.isthe.com/chongo/tech/comp/fnv/) of the string once
    per hash, hash i starting from the offset basis + 31 * i. The values must
    not change: exported filters (also used by pyprobables) depend on them.
    All the hashes are computed in one pass over the string; independent
    lanes also let the CPU overlap the multiplications. */
#define FNV_OFFSET 14695981039346656037ULL
#define FNV_PRIME  1099511628211ULL
#define HASH_LANES 8
static void __default_hashes(const char *str, unsigned int num_hashes, uint64_t *out) {
    const unsigned char *s = (const unsigned char*)str;
    size_t len = strlen(str);
    unsigned int base;
    for (base = 0; base < num_hashes; base += HASH_LANES) {
        uint64_t h[HASH_LANES];
        unsigned int j, n = (num_hashes - base < HASH_LANES) ? num_hashes - base : HASH_LANES;
        size_t c;
        for (j = 0; j < HASH_LANES; ++j) {
            h[j] = FNV_OFFSET + 31 * (uint64_t)(base + j);
        }
        for (c = 0; c < len; ++c) {
            #pragma GCC unroll 8
            for (j = 0; j < HASH_LANES; ++j) {  // keep the lanes in registers
                h[j] = (h[j] ^ s[c]) * FNV_PRIME;
            }
        }
        for (j = 0; j < n; ++j) {
            out[base + j] = h[j];
        }
    }
}

/* NOTE: The caller will free the results */
static uint64_t* __default_hash(int num_hashes, const char *str) {
    uint64_t *results = (uint64_t*)calloc(num_hashes > 0 ? num_hashes : 1, sizeof(uint64_t));
    if (results == NULL) {  // out of memory; the callers return a failure
        return NULL;
    }
    if (num_hashes > 0) {
        __default_hashes(str, (unsigned int)num_hashes, results);
    }
    return results;
}

/*  The filter's hashes of `str`: the default hash goes into `buf` when it fits
    (no allocation); otherwise an allocated array the caller frees (compare the
    result with `buf`). NULL if that allocation fails. */
static uint64_t* __hashes(const BloomFilter *bf, const char *str, uint64_t *buf, unsigned int buf_len) {
    if (bf->hash_function == __default_hash && bf->number_hashes <= buf_len) {
        __default_hashes(str, bf->number_hashes, buf);
        return buf;
    }
    return bloom_filter_calculate_hashes(bf, str, bf->number_hashes);
}
