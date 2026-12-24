// Persistent red-black tree with Okasaki's insertion, after the `rbtree-ck`
// benchmark of the Perceus paper: the same inserts as `rbtree`, but every
// F-th version of the tree is kept alive in a list, so most of each new path
// shares subtrees with a kept version. Nodes are immutable and heap allocated
// under the Go garbage collector.

package main

import (
	"fmt"
	"os"
	"strconv"
)

type color uint8

const (
	red color = iota
	black
)

// A nil *node is the empty tree.
type node struct {
	color color
	left  *node
	key   int64
	value bool
	right *node
}

func isRed(tree *node) bool {
	return tree != nil && tree.color == red
}

func balance(c color, left *node, key int64, value bool, right *node) *node {
	if c == black {
		if isRed(left) && isRed(left.left) {
			l := left.left
			return &node{red, &node{black, l.left, l.key, l.value, l.right}, left.key, left.value,
				&node{black, left.right, key, value, right}}
		}
		if isRed(left) && isRed(left.right) {
			m := left.right
			return &node{red, &node{black, left.left, left.key, left.value, m.left}, m.key, m.value,
				&node{black, m.right, key, value, right}}
		}
		if isRed(right) && isRed(right.left) {
			m := right.left
			return &node{red, &node{black, left, key, value, m.left}, m.key, m.value,
				&node{black, m.right, right.key, right.value, right.right}}
		}
		if isRed(right) && isRed(right.right) {
			r := right.right
			return &node{red, &node{black, left, key, value, right.left}, right.key, right.value,
				&node{black, r.left, r.key, r.value, r.right}}
		}
	}
	return &node{c, left, key, value, right}
}

func insertBelow(tree *node, key int64, value bool) *node {
	if tree == nil {
		return &node{red, nil, key, value, nil}
	}
	if key < tree.key {
		return balance(tree.color, insertBelow(tree.left, key, value), tree.key, tree.value, tree.right)
	}
	if key > tree.key {
		return balance(tree.color, tree.left, tree.key, tree.value, insertBelow(tree.right, key, value))
	}
	return &node{tree.color, tree.left, key, value, tree.right}
}

func insert(tree *node, key int64, value bool) *node {
	grown := insertBelow(tree, key, value)
	return &node{black, grown.left, grown.key, grown.value, grown.right}
}

func countTrue(tree *node, total int64) int64 {
	if tree == nil {
		return total
	}
	total = countTrue(tree.left, total)
	if tree.value {
		total++
	}
	return countTrue(tree.right, total)
}

func main() {
	n := int64(10)
	every := int64(5)
	if len(os.Args) > 1 {
		if v, err := strconv.ParseInt(os.Args[1], 10, 64); err == nil {
			n = v
		}
	}
	if len(os.Args) > 2 {
		if v, err := strconv.ParseInt(os.Args[2], 10, 64); err == nil && v > 0 {
			every = v
		}
	}

	var tree *node
	var kept []*node
	for key := n; key >= 1; key-- {
		tree = insert(tree, key, key%10 == 0)
		if key%every == 0 {
			kept = append(kept, tree)
		}
	}

	fmt.Printf("rbtree_ck count: %d trees: %d\n", countTrue(tree, 0), len(kept))
}
