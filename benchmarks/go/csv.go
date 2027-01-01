package main

import (
	"encoding/csv"
	"fmt"
	"io"
	"os"
	"sort"
	"strconv"
	"strings"
)

func main() {
	path := os.Args[len(os.Args)-1]
	file, err := os.Open(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	defer file.Close()

	reader := csv.NewReader(file)
	if _, err := reader.Read(); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}

	records := 0
	quantitySum := 0
	amountCents := 0
	quotedBytes := 0
	categoryCounts := map[string]int{}
	for {
		record, err := reader.Read()
		if err == io.EOF {
			break
		}
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		records++
		quantity, _ := strconv.Atoi(record[1])
		quantitySum += quantity
		cents, _ := strconv.Atoi(strings.Replace(record[2], ".", "", 1))
		amountCents += cents
		categoryCounts[record[3]]++
		quotedBytes += len(record[5])
	}

	categories := make([]string, 0, len(categoryCounts))
	for category := range categoryCounts {
		categories = append(categories, category)
	}
	sort.Strings(categories)

	fmt.Printf("csv records: %d\n", records)
	fmt.Printf("csv quantity sum: %d\n", quantitySum)
	fmt.Printf("csv amount cents: %d\n", amountCents)
	for _, category := range categories {
		fmt.Printf("csv category %s: %d\n", category, categoryCounts[category])
	}
	fmt.Printf("csv quoted bytes: %d\n", quotedBytes)
}
