package main

import "fmt"

const usage = `usage:
  demo\path [flags]`

type Shape interface{ Area() float64 }

/* entry
   point */
func main() {
	values := map[string]int{"a": 1, "b": 0xFF}
	for key, value := range values {
		fmt.Println(key, value, 'x', nil == nil) // print
	}
}
