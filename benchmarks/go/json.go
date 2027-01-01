package main

import (
	"encoding/json"
	"fmt"
	"math"
	"os"
)

// fieldSum adds one coordinate field over every entry, in document order.
func fieldSum(entries []any, name string) float64 {
	sum := 0.0
	for _, entry := range entries {
		fields, _ := entry.(map[string]any)
		value, _ := fields[name].(float64)
		sum += value
	}
	return sum
}

func scaledMean(sum float64, count int) int64 {
	return int64(math.Round(sum / float64(count) * 1e9))
}

func main() {
	path := os.Args[len(os.Args)-1]
	data, err := os.ReadFile(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}

	var document any
	if err := json.Unmarshal(data, &document); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}

	fields, _ := document.(map[string]any)
	entries, _ := fields["coordinates"].([]any)
	count := len(entries)

	rendered, err := json.Marshal(document)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}

	fmt.Printf("json coordinates: %d\n", count)
	fmt.Printf("json mean x: %d y: %d z: %d\n",
		scaledMean(fieldSum(entries, "x"), count),
		scaledMean(fieldSum(entries, "y"), count),
		scaledMean(fieldSum(entries, "z"), count))
	fmt.Printf("json rendered bytes: %d\n", len(rendered))
}
