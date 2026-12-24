"""Persistent red-black tree with Okasaki's insertion, after the `rbtree-ck`
benchmark of the Perceus paper: the same inserts as `rbtree`, but every F-th
version of the tree is kept alive in a list, so most of each new path shares
subtrees with a kept version. A node is the tuple (color, left, key, value,
right) and None is the empty tree."""

import sys

RED = 0
BLACK = 1


def balance(color, left, key, value, right):
    if color == BLACK:
        if left is not None and left[0] == RED:
            l_left = left[1]
            if l_left is not None and l_left[0] == RED:
                return (RED, (BLACK, l_left[1], l_left[2], l_left[3], l_left[4]),
                        left[2], left[3], (BLACK, left[4], key, value, right))
            l_right = left[4]
            if l_right is not None and l_right[0] == RED:
                return (RED, (BLACK, left[1], left[2], left[3], l_right[1]),
                        l_right[2], l_right[3], (BLACK, l_right[4], key, value, right))
        if right is not None and right[0] == RED:
            r_left = right[1]
            if r_left is not None and r_left[0] == RED:
                return (RED, (BLACK, left, key, value, r_left[1]),
                        r_left[2], r_left[3], (BLACK, r_left[4], right[2], right[3], right[4]))
            r_right = right[4]
            if r_right is not None and r_right[0] == RED:
                return (RED, (BLACK, left, key, value, right[1]),
                        right[2], right[3], (BLACK, r_right[1], r_right[2], r_right[3], r_right[4]))
    return (color, left, key, value, right)


def insert_below(tree, key, value):
    if tree is None:
        return (RED, None, key, value, None)
    color, left, node_key, node_value, right = tree
    if key < node_key:
        return balance(color, insert_below(left, key, value), node_key, node_value, right)
    if key > node_key:
        return balance(color, left, node_key, node_value, insert_below(right, key, value))
    return (color, left, key, value, right)


def insert(tree, key, value):
    grown = insert_below(tree, key, value)
    return (BLACK, grown[1], grown[2], grown[3], grown[4])


def count_true(tree, total):
    if tree is None:
        return total
    total = count_true(tree[1], total)
    if tree[3]:
        total += 1
    return count_true(tree[4], total)


def main():
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 10
    every = int(sys.argv[2]) if len(sys.argv) > 2 else 5
    tree = None
    kept = []
    for key in range(n, 0, -1):
        tree = insert(tree, key, key % 10 == 0)
        if key % every == 0:
            kept.append(tree)
    print("rbtree_ck count: %d trees: %d" % (count_true(tree, 0), len(kept)))


if __name__ == "__main__":
    main()
