package paxos

// Loaded with go test -overlay; the recorded Go reference stays unchanged.
import (
	"coms4113/hw5/pkg/base"
	"testing"
)

func finalServer() *Server {
	s := NewServer([]base.Address{"s1", "s2", "s3"}, 0, "v1")
	s.StartPropose()
	s.HandlerResponse()
	return s
}

func finalPromise(from base.Address, session int) *ProposeResponse {
	return &ProposeResponse{CoreMessage: base.MakeCoreMessage(from, "s1"), Ok: true, SessionId: session}
}

func TestFinalReplyIsolation(t *testing.T) {
	s := finalServer()
	one := s.MessageHandler(finalPromise("s1", 1))[0].(*Server)
	if s.proposer.ResponseCount != 0 || s.proposer.Responses[0] {
		t.Fatal("handler mutated input")
	}
	duplicate := one.MessageHandler(finalPromise("s1", 1))
	if len(duplicate) != 1 || duplicate[0].(*Server).proposer.ResponseCount != 1 {
		t.Fatal("duplicate counted twice")
	}
	stale := one.MessageHandler(finalPromise("s2", 0))
	if len(stale) != 1 || stale[0].(*Server).proposer.ResponseCount != 1 {
		t.Fatal("stale reply counted")
	}
	both := one.MessageHandler(finalPromise("s2", 1))
	if len(both) != 2 {
		t.Fatal("majority must allow advance and wait")
	}
	advance, wait := both[0].(*Server), both[1].(*Server)
	if advance.proposer.Phase != Accept || wait.proposer.Phase != Propose {
		t.Fatal("wrong successor phases")
	}
	advance.proposer.Responses[2] = true
	if wait.proposer.Responses[2] || one.proposer.Responses[1] {
		t.Fatal("successor bitmaps alias")
	}
}

func TestFinalRetryPreservesDecisionAndResetsRound(t *testing.T) {
	s := finalServer()
	s.agreedValue = "v1"
	s.proposer.Responses[1] = true
	s.proposer.ResponseCount = 1
	old := s.proposer.Responses
	s.StartPropose()
	if s.agreedValue != "v1" || s.proposer.SessionId != 2 || s.proposer.ResponseCount != 0 || s.proposer.Responses[1] || !old[1] {
		t.Fatal("retry lost decision, reused bitmap, or retained bookkeeping")
	}
}

func TestFinalEqualBallotIsRejected(t *testing.T) {
	s := NewServer([]base.Address{"s1", "s2", "s3"}, 1, nil)
	msg := &ProposeRequest{CoreMessage: base.MakeCoreMessage("s1", "s2"), N: 1, SessionId: 1}
	accepted := s.MessageHandler(msg)[0].(*Server)
	if !accepted.HandlerResponse()[0].(*ProposeResponse).Ok {
		t.Fatal("fresh prepare refused")
	}
	rejected := accepted.MessageHandler(msg)[0].(*Server)
	if rejected.HandlerResponse()[0].(*ProposeResponse).Ok {
		t.Fatal("equal prepare granted")
	}
}
