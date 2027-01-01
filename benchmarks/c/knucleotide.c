/* k-nucleotide, written from the Computer Language Benchmarks Game's rules,
 * single threaded. The counting table is an open-addressing hash table written
 * here (C has no standard one): each key points into the sequence, so counting
 * allocates nothing per k-mer. Percentages are integer arithmetic. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *key; /* NULL marks an empty slot */
    long count;
} Entry;

typedef struct {
    Entry *slots;
    size_t capacity; /* a power of two */
    size_t used;
    size_t key_length;
} Table;

static size_t hash_key(const char *key, size_t length) {
    size_t hash = 1469598103934665603ULL; /* FNV-1a */
    for (size_t i = 0; i < length; i++) {
        hash ^= (unsigned char)key[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

static void table_init(Table *table, size_t key_length) {
    table->capacity = 64;
    table->slots = calloc(table->capacity, sizeof(Entry));
    table->used = 0;
    table->key_length = key_length;
}

static Entry *find_slot(Entry *slots, size_t capacity, const char *key, size_t length) {
    size_t slot = hash_key(key, length) & (capacity - 1);
    while (slots[slot].key && memcmp(slots[slot].key, key, length) != 0) {
        slot = (slot + 1) & (capacity - 1);
    }
    return &slots[slot];
}

static void table_grow(Table *table) {
    size_t capacity = table->capacity * 2;
    Entry *slots = calloc(capacity, sizeof(Entry));
    for (size_t i = 0; i < table->capacity; i++) {
        if (table->slots[i].key) {
            *find_slot(slots, capacity, table->slots[i].key, table->key_length) = table->slots[i];
        }
    }
    free(table->slots);
    table->slots = slots;
    table->capacity = capacity;
}

static void table_add(Table *table, const char *key) {
    Entry *entry = find_slot(table->slots, table->capacity, key, table->key_length);
    if (!entry->key) {
        entry->key = key;
        table->used++;
        if (table->used * 2 > table->capacity) {
            table_grow(table);
            entry = find_slot(table->slots, table->capacity, key, table->key_length);
        }
    }
    entry->count++;
}

static void count_kmers(Table *table, const char *sequence, long length, size_t k) {
    table_init(table, k);
    for (long start = 0; start + (long)k <= length; start++) table_add(table, sequence + start);
}

static long table_get(const Table *table, const char *key) {
    Entry *entry = find_slot(table->slots, table->capacity, key, table->key_length);
    return entry->key ? entry->count : 0;
}

static size_t sort_length;
static int ranked_order(const void *left, const void *right) {
    const Entry *a = left, *b = right;
    if (a->count != b->count) return a->count < b->count ? 1 : -1;
    return memcmp(a->key, b->key, sort_length);
}

static void print_frequencies(const char *sequence, long length, size_t k) {
    Table table;
    count_kmers(&table, sequence, length, k);
    long total = length - (long)k + 1;
    Entry *ranked = malloc(table.used * sizeof(Entry));
    size_t used = 0;
    for (size_t i = 0; i < table.capacity; i++) {
        if (table.slots[i].key) ranked[used++] = table.slots[i];
    }
    sort_length = k;
    qsort(ranked, used, sizeof(Entry), ranked_order);
    for (size_t i = 0; i < used; i++) {
        /* count / total as thousandths of a percent, rounded half up */
        long scaled = (ranked[i].count * 200000 + total) / (2 * total);
        printf("%.*s %ld.%03ld\n", (int)k, ranked[i].key, scaled / 1000, scaled % 1000);
    }
    printf("\n");
    free(ranked);
    free(table.slots);
}

static const char *const SPECIFIC[] = {"GGT", "GGTA", "GGTATT", "GGTATTTTAATT",
                                       "GGTATTTTAATTTATAGT"};

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: knucleotide INPUT\n"); return 1; }
    FILE *file = fopen(argv[argc - 1], "rb");
    if (!file) { perror("fopen"); return 1; }
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    char *text = malloc((size_t)size + 1);
    if (fread(text, 1, (size_t)size, file) != (size_t)size) return 1;
    fclose(file);
    text[size] = 0;

    /* The sequence is everything after the ">THREE" header line, without
     * newlines, in upper case. */
    char *header = strstr(text, ">THREE");
    char *body = header ? strchr(header, '\n') : NULL;
    char *sequence = text;
    long length = 0;
    if (body) {
        for (const char *p = body + 1; *p; p++) {
            if (*p == '\n') continue;
            sequence[length++] = (*p >= 'a' && *p <= 'z') ? (char)(*p - 'a' + 'A') : *p;
        }
    }

    print_frequencies(sequence, length, 1);
    print_frequencies(sequence, length, 2);
    for (size_t i = 0; i < sizeof(SPECIFIC) / sizeof(SPECIFIC[0]); i++) {
        Table table;
        count_kmers(&table, sequence, length, strlen(SPECIFIC[i]));
        printf("%ld\t%s\n", table_get(&table, SPECIFIC[i]), SPECIFIC[i]);
        free(table.slots);
    }
    free(text);
    return 0;
}
