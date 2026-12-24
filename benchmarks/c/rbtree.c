// The imperative ceiling for `rbtree`: an in-place red-black tree insert with
// parent pointers (the CLRS algorithm), one malloc per key, the whole tree
// freed at the end. Unlike the other columns it is NOT the persistent Okasaki
// tree: it mutates one tree and keeps no old versions, the way the Perceus
// paper compared its functional programs against C++'s std::map. There is no C
// column for `rbtree_ck`, since an imperative tree cannot keep old versions.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { RED = 0, BLACK = 1 };

typedef struct Node {
    struct Node *parent;
    struct Node *left;
    struct Node *right;
    int64_t key;
    unsigned char color;
    unsigned char value;
} Node;

typedef struct {
    Node *root;
} Tree;

static void rotate_left(Tree *tree, Node *x) {
    Node *y = x->right;
    x->right = y->left;
    if (y->left) y->left->parent = x;
    y->parent = x->parent;
    if (!x->parent) tree->root = y;
    else if (x == x->parent->left) x->parent->left = y;
    else x->parent->right = y;
    y->left = x;
    x->parent = y;
}

static void rotate_right(Tree *tree, Node *x) {
    Node *y = x->left;
    x->left = y->right;
    if (y->right) y->right->parent = x;
    y->parent = x->parent;
    if (!x->parent) tree->root = y;
    else if (x == x->parent->right) x->parent->right = y;
    else x->parent->left = y;
    y->right = x;
    x->parent = y;
}

static void fix_after_insert(Tree *tree, Node *node) {
    while (node->parent && node->parent->color == RED) {
        Node *parent = node->parent;
        Node *grand = parent->parent;
        if (parent == grand->left) {
            Node *uncle = grand->right;
            if (uncle && uncle->color == RED) {
                parent->color = BLACK;
                uncle->color = BLACK;
                grand->color = RED;
                node = grand;
            } else {
                if (node == parent->right) {
                    node = parent;
                    rotate_left(tree, node);
                    parent = node->parent;
                }
                parent->color = BLACK;
                grand->color = RED;
                rotate_right(tree, grand);
            }
        } else {
            Node *uncle = grand->left;
            if (uncle && uncle->color == RED) {
                parent->color = BLACK;
                uncle->color = BLACK;
                grand->color = RED;
                node = grand;
            } else {
                if (node == parent->left) {
                    node = parent;
                    rotate_right(tree, node);
                    parent = node->parent;
                }
                parent->color = BLACK;
                grand->color = RED;
                rotate_left(tree, grand);
            }
        }
    }
    tree->root->color = BLACK;
}

static void insert(Tree *tree, int64_t key, unsigned char value) {
    Node *node = malloc(sizeof(Node));
    node->left = NULL;
    node->right = NULL;
    node->key = key;
    node->color = RED;
    node->value = value;

    Node *parent = NULL;
    Node *cursor = tree->root;
    while (cursor) {
        parent = cursor;
        if (key < cursor->key) cursor = cursor->left;
        else if (key > cursor->key) cursor = cursor->right;
        else {
            cursor->value = value;
            free(node);
            return;
        }
    }
    node->parent = parent;
    if (!parent) tree->root = node;
    else if (key < parent->key) parent->left = node;
    else parent->right = node;
    fix_after_insert(tree, node);
}

static int64_t count_true(const Node *node, int64_t total) {
    if (!node) return total;
    total = count_true(node->left, total);
    if (node->value) total++;
    return count_true(node->right, total);
}

static void free_tree(Node *node) {
    if (!node) return;
    free_tree(node->left);
    free_tree(node->right);
    free(node);
}

int main(int argc, char **argv) {
    int64_t n = argc > 1 ? atoll(argv[1]) : 10;
    Tree tree = {NULL};

    for (int64_t key = n; key >= 1; key--) {
        insert(&tree, key, key % 10 == 0);
    }

    printf("rbtree count: %lld\n", (long long)count_true(tree.root, 0));
    free_tree(tree.root);
    return 0;
}
