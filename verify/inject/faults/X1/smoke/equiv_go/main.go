package main

import (
	"fmt"
	"os"
)

func main() {
	checked, differ := 0, 0
	for total := 0; total <= 4096; total++ {
		for success := -3; success <= total+3; success++ {
			original := success >= (total/2)+1
			rewritten := success > total/2
			checked++
			if original != rewritten {
				differ++
				fmt.Printf("differ total=%d success=%d\n", total, success)
			}
		}
	}
	fmt.Printf("go equivalence: totals 0..4096, success -3..total+3, checked=%d differ=%d\n", checked, differ)
	if differ != 0 {
		os.Exit(1)
	}
}
