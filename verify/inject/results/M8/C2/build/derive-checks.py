from pathlib import Path

tests = Path("../review/tests")

def read(name):
    return (tests / f"{name}.c").read_text()

def write_check(name, source, call):
    # Keep each scenario in its own process to contain assertion failures.
    body = source.split("\nint main(void)\n", 1)[0]
    Path(f"{name}.c").write_text(
        f"{body}\n\nint main(void)\n{{\n    {call}();\n    return 0;\n}}\n"
    )

ordinary = read("ordinary")
progress = read("progress")
boundaries = read("boundaries")
write_check("h01", ordinary, "collision")
write_check(
    "h02",
    ordinary.replace("    timer(&s, S1);\n    assert(s.pending_count == 0);\n    command",
                     "    command").replace(
        '    puts("stability: after a learned timer and a v2 command, all 3 still learned v1");\n',
        "",
    ),
    "validity_and_stability",
)
write_check("h03", ordinary, "duplicate_certificate")
write_check("h04", ordinary, "validity_and_stability")
h05 = ordinary.split('    puts("enabled:', 1)[0]
write_check("h05", h05 + """    puts("enabled: all 3 timers returned one successor with an empty outbox");
    finish(&s);
}
""", "validity_and_stability")
write_check("h06", progress, "drop_decide_to_minority")
write_check("h07", progress, "restart_before_replies")
write_check("h08", progress, "wait_on_optional_successor")
write_check("h09", progress, "duplicate_prepare_refusals")
write_check("h10", progress, "competing_proposers")
write_check("h11", boundaries, "ballot_wrap")
write_check("h12", boundaries, "session_alias")

h04_probe = ordinary.replace(
    "    timer(&s, S1);\n    assert(s.pending_count == 0);\n    command",
    """    timer(&s, S1);
    printf("learned timer queued %zu messages\\n", s.pending_count);
    while (s.pending_count != 0) {
        deliver_at(&s, 0, false, false);
        for (int i = 0; i < NODE_COUNT; ++i) {
            assert(eq(s.nodes[i].attribute.agreed_value, v1()));
        }
    }
    PaxosInt next_ballot = s.nodes[S2].attribute.n_p + 1;
    command""",
)
h04_probe = h04_probe.replace(
    "voters(&s, 2, v1()) == 7 && voters(&s, 2, v2()) == 0",
    "voters(&s, next_ballot, v1()) == 7 && voters(&s, next_ballot, v2()) == 0",
).replace(
    '    puts("validity: nil starts accepted nothing; ballots 1 and 2 each accepted v1 at 3 nodes");',
    '    printf("v2 command ran at ballot %lld and all 3 accepted v1\\n", (long long)next_ballot);',
)
write_check("probe-h04", h04_probe, "validity_and_stability")

h06_probe = progress.replace(
    """    for (int i = 0; i < 12; ++i) {
        timer(&s, S1);
        assert(s.pending_count == 0);
    }
    assert(eq(s.nodes[S1].attribute.agreed_value, v1()));
    assert(eq(s.nodes[S2].attribute.agreed_value, v1()));
    assert(eq(s.nodes[S3].attribute.agreed_value, paxos_nil()));
    puts("minority: only s3's Decide dropped; decisions v1/v1/nil after 12 empty s1 timeouts");""",
    """    assert(eq(s.nodes[S3].attribute.agreed_value, paxos_nil()));
    timer(&s, S1);
    printf("first learned timer queued %zu messages\\n", s.pending_count);
    drain(&s);
    assert(eq(s.nodes[S1].attribute.agreed_value, v1()));
    assert(eq(s.nodes[S2].attribute.agreed_value, v1()));
    PaxosValue learned = s.nodes[S3].attribute.agreed_value;
    assert(eq(learned, v1()) || eq(learned, paxos_nil()));
    printf("s3 after delivering all retry traffic: %s\\n",
           eq(learned, v1()) ? "v1" : "nil");""",
)
write_check("probe-h06", h06_probe, "drop_decide_to_minority")
