// k-nucleotide, written from the Computer Language Benchmarks Game's rules,
// single threaded: count every k-mer of the ">THREE" sequence in a map. The
// percentages are integer arithmetic so every port prints the same digits.
package main

import (
	"bufio"
	"fmt"
	"os"
	"sort"
	"strings"
)

type kmerCount struct {
	key   string
	count int
}

func countKmers(sequence string, k int) map[string]int {
	counts := make(map[string]int)
	for start := 0; start+k <= len(sequence); start++ {
		counts[sequence[start:start+k]]++
	}
	return counts
}

func printFrequencies(out *bufio.Writer, sequence string, k int) {
	counts := countKmers(sequence, k)
	total := len(sequence) - k + 1
	ranked := make([]kmerCount, 0, len(counts))
	for key, count := range counts {
		ranked = append(ranked, kmerCount{key, count})
	}
	sort.Slice(ranked, func(i, j int) bool {
		if ranked[i].count != ranked[j].count {
			return ranked[i].count > ranked[j].count
		}
		return ranked[i].key < ranked[j].key
	})
	for _, entry := range ranked {
		// count / total as thousandths of a percent, rounded half up.
		scaled := (entry.count*200000 + total) / (2 * total)
		fmt.Fprintf(out, "%s %d.%03d\n", entry.key, scaled/1000, scaled%1000)
	}
	fmt.Fprintln(out)
}

func main() {
	data, err := os.ReadFile(os.Args[len(os.Args)-1])
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	text := string(data)
	body := ""
	if header := strings.Index(text, ">THREE"); header >= 0 {
		if newline := strings.IndexByte(text[header:], '\n'); newline >= 0 {
			body = text[header+newline+1:]
		}
	}
	sequence := strings.ToUpper(strings.ReplaceAll(body, "\n", ""))

	out := bufio.NewWriter(os.Stdout)
	defer out.Flush()
	printFrequencies(out, sequence, 1)
	printFrequencies(out, sequence, 2)
	for _, kmer := range []string{"GGT", "GGTA", "GGTATT", "GGTATTTTAATT", "GGTATTTTAATTTATAGT"} {
		fmt.Fprintf(out, "%d\t%s\n", countKmers(sequence, len(kmer))[kmer], kmer)
	}
}
