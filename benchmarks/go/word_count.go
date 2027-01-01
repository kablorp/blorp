package main

import (
	"fmt"
	"os"
	"sort"
	"strings"
)

type wordCount struct {
	word  string
	count int
}

func main() {
	path := os.Args[len(os.Args)-1]
	data, err := os.ReadFile(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}

	counts := make(map[string]int)
	total := 0
	for _, word := range strings.Fields(string(data)) {
		counts[strings.ToLower(word)]++
		total++
	}

	ranked := make([]wordCount, 0, len(counts))
	for word, count := range counts {
		ranked = append(ranked, wordCount{word, count})
	}
	sort.Slice(ranked, func(i, j int) bool {
		if ranked[i].count != ranked[j].count {
			return ranked[i].count > ranked[j].count
		}
		return ranked[i].word < ranked[j].word
	})

	fmt.Printf("word_count words: %d distinct: %d\n", total, len(ranked))
	for _, entry := range ranked[:10] {
		fmt.Printf("%d %s\n", entry.count, entry.word)
	}
}
