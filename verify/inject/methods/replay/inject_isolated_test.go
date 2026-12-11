package paxos

// Fallback for the Go side of M2 (verify/inject/methods/replay/m2.py).
//
// The driver first runs Part A's TestPaxosCorpusTrace unchanged. Only if that
// run fails (a panic or t.Fatalf inside some case stops the whole batch and
// loses the buffered trace) is this file added to the overlay, next to
// tests/go_oracle_test.go and tests/go_corpus_test.go, and
// TestInjectCorpusIsolated run on the same batch. It replays every case with
// the same runCorpusCase, each in its own subtest with a recover, flushes the
// trace after each case, and writes one status line per case to the file
// named by INJECT_GO_STATUS:
//   CASE <k> ok=<true|false>
//   PANIC <k> <value>          (before the CASE line, when the case panicked)
// Trace lines of cases that complete are identical to TestPaxosCorpusTrace.

import (
	"bufio"
	"encoding/hex"
	"fmt"
	"os"
	"strings"
	"testing"
)

func TestInjectCorpusIsolated(t *testing.T) {
	input, err := os.Open(os.Getenv("PAXOS_TRACE_FIXTURE"))
	if err != nil {
		t.Fatal(err)
	}
	defer input.Close()
	output, err := os.Create(os.Getenv("PAXOS_CORPUS_TRACE"))
	if err != nil {
		t.Fatal(err)
	}
	defer output.Close()
	status, err := os.Create(os.Getenv("INJECT_GO_STATUS"))
	if err != nil {
		t.Fatal(err)
	}
	defer status.Close()

	writer := bufio.NewWriter(output)
	trace := traceWriter{writer}
	scanner := bufio.NewScanner(input)
	for index := 0; scanner.Scan(); index++ {
		data, err := hex.DecodeString(scanner.Text())
		if err != nil {
			t.Fatalf("case %d: %v", index, err)
		}
		caseIndex := index
		ok := t.Run(fmt.Sprintf("case%d", caseIndex), func(st *testing.T) {
			defer func() {
				if r := recover(); r != nil {
					message := strings.ReplaceAll(fmt.Sprint(r), "\n", " ")
					fmt.Fprintf(status, "PANIC %d %s\n", caseIndex, message)
					st.Fail()
				}
			}()
			trace.runCorpusCase(st, caseIndex, data)
		})
		if err := writer.Flush(); err != nil {
			t.Fatal(err)
		}
		fmt.Fprintf(status, "CASE %d ok=%t\n", caseIndex, ok)
	}
	if err := scanner.Err(); err != nil {
		t.Fatal(err)
	}
}
