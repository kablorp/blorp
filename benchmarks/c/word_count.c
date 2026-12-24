#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Open-addressing table of lowercased words; the key points into a copy of the
 * file, which is lowercased in place, so no per-word allocation happens. */
typedef struct {
    const char *word;
    size_t length;
    long count;
} Entry;

static size_t hash_word(const char *word, size_t length) {
    size_t hash = 1469598103934665603ULL; /* FNV-1a */
    for (size_t i = 0; i < length; i++) {
        hash ^= (unsigned char)word[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

static int is_space(char c) { return c == ' ' || c == '\t' || c == '\n'; }

static int rank_order(const void *left, const void *right) {
    const Entry *a = left, *b = right;
    if (a->count != b->count) return a->count < b->count ? 1 : -1;
    size_t shared = a->length < b->length ? a->length : b->length;
    int order = memcmp(a->word, b->word, shared);
    if (order != 0) return order;
    return a->length < b->length ? -1 : a->length > b->length;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: word_count INPUT\n"); return 1; }
    FILE *file = fopen(argv[argc - 1], "rb");
    if (!file) { perror("fopen"); return 1; }
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    char *text = malloc((size_t)size + 1);
    if (fread(text, 1, (size_t)size, file) != (size_t)size) {
        fclose(file);
        free(text);
        return 1;
    }
    fclose(file);

    size_t capacity = 1 << 17;
    Entry *table = calloc(capacity, sizeof(Entry));
    size_t distinct = 0;
    long total = 0;
    long position = 0;
    while (position < size) {
        while (position < size && is_space(text[position])) position++;
        long start = position;
        while (position < size && !is_space(text[position])) {
            if (text[position] >= 'A' && text[position] <= 'Z') text[position] += 'a' - 'A';
            position++;
        }
        if (position == start) break;
        size_t length = (size_t)(position - start);
        size_t slot = hash_word(text + start, length) & (capacity - 1);
        while (table[slot].word && !(table[slot].length == length &&
                                     memcmp(table[slot].word, text + start, length) == 0)) {
            slot = (slot + 1) & (capacity - 1);
        }
        if (!table[slot].word) {
            table[slot].word = text + start;
            table[slot].length = length;
            distinct++;
        }
        table[slot].count++;
        total++;
    }

    Entry *ranked = malloc(distinct * sizeof(Entry));
    size_t used = 0;
    for (size_t slot = 0; slot < capacity; slot++) {
        if (table[slot].word) ranked[used++] = table[slot];
    }
    qsort(ranked, used, sizeof(Entry), rank_order);

    printf("word_count words: %ld distinct: %zu\n", total, distinct);
    for (size_t i = 0; i < 10 && i < used; i++) {
        printf("%ld %.*s\n", ranked[i].count, (int)ranked[i].length, ranked[i].word);
    }
    free(ranked);
    free(table);
    free(text);
    return 0;
}
