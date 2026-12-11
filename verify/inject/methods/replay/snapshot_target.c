/*
 * M1s fuzz target: fuzzing/fuzz.c extended to the attribute snapshot API.
 *
 * The loop is the loop of fuzzing/fuzz.c (same scheduler, same decoding, same
 * abort on a failed step or on a scheduler-consistency failure). In addition,
 * before every step it takes a snapshot (paxos_server_attribute) of each node
 * of the schedule; after the step it reads every field of each snapshot,
 * including all reply bits and the bytes of its borrowed strings, and then
 * frees it with paxos_server_attribute_free. The Part A harness never called
 * the snapshot API.
 *
 * Build switches:
 *   -DSNAPSHOT_API_C0     use the frozen C0 API: the snapshot is returned by
 *                         value and there is no free function (variant N1).
 *   -DREPLAY_SNAPSHOTS=0  take no snapshots. The target is then the fuzz.c loop
 *                         plus step tracking; M1 uses this twin only to report
 *                         the step and the failed check of its first crash.
 *
 * Include order matters: "paxos.h" resolves through -I to the variant's header
 * directory (c1 or c0) and is included first, so schedule.h's own include of
 * ../c1/paxos.h is skipped by the shared include guard. The two headers declare
 * identical types and differ only in the snapshot functions.
 */
#include "paxos.h"
#include "schedule.h"

#include <stdint.h>
#include <stdlib.h>

#ifndef REPLAY_SNAPSHOTS
#define REPLAY_SNAPSHOTS 1
#endif

/* Read by replay_main.c (weak there). */
long replay_current_step = -1;
const char *replay_fail_reason;
unsigned long replay_snapshot_count;
/* Activation probe for the snapshot-lifetime condition: a snapshot whose reply
 * bitmap is the node's live bitmap from before the step, where the step then
 * released that bitmap (the node now holds a different one). It only compares
 * pointer values and never dereferences the released bitmap. For C1-style
 * snapshots, which own a copy, it can never hold. */
unsigned long replay_stale_snapshot_count;
volatile uint64_t replay_snapshot_sink;

static void fail(const char *reason)
{
    replay_fail_reason = reason;
    abort();
}

#if REPLAY_SNAPSHOTS
static void take_snapshot(const PaxosServer *node, PaxosServerAttribute *out)
{
#ifdef SNAPSHOT_API_C0
    *out = paxos_server_attribute(node);
#else
    if (paxos_server_attribute(node, out) != PAXOS_OK) {
        fail("paxos_server_attribute_did_not_return_PAXOS_OK");
    }
#endif
    ++replay_snapshot_count;
}

static void release_snapshot(PaxosServerAttribute *snapshot)
{
#ifdef SNAPSHOT_API_C0
    (void)snapshot; /* C0 has no free function: the snapshot borrows the bitmap. */
#else
    paxos_server_attribute_free(snapshot);
#endif
}

static uint64_t mix(uint64_t hash, uint64_t value)
{
    return (hash ^ value) * 0x100000001b3ULL;
}

static uint64_t read_text(uint64_t hash, PaxosString text)
{
    hash = mix(hash, (uint64_t)(uintptr_t)text.data);
    hash = mix(hash, (uint64_t)text.length);
    for (size_t i = 0; i < text.length; ++i) {
        hash = mix(hash, (unsigned char)text.data[i]);
    }
    return hash;
}

static uint64_t read_value(uint64_t hash, PaxosValue value)
{
    hash = mix(hash, (uint64_t)value.kind);
    switch (value.kind) {
    case PAXOS_VALUE_NIL:
        break;
    case PAXOS_VALUE_STRING:
    case PAXOS_VALUE_ADDRESS:
        hash = read_text(hash, value.data.text);
        break;
    case PAXOS_VALUE_INT:
        hash = mix(hash, (uint64_t)value.data.integer);
        break;
    case PAXOS_VALUE_BOOL:
        hash = mix(hash, value.data.boolean ? 1U : 0U);
        break;
    }
    return hash;
}

/* Every field of PaxosServerAttribute and PaxosProposer, in declaration order. */
static uint64_t read_snapshot(const PaxosServerAttribute *attr)
{
    uint64_t hash = 1469598103934665603ULL;
    hash = mix(hash, (uint64_t)(uintptr_t)attr->peers);
    hash = mix(hash, (uint64_t)attr->peer_count);
    for (size_t i = 0; i < attr->peer_count; ++i) {
        hash = read_text(hash, attr->peers[i]);
    }
    hash = mix(hash, (uint64_t)attr->me);
    hash = mix(hash, (uint64_t)attr->n_p);
    hash = mix(hash, (uint64_t)attr->n_a);
    hash = read_value(hash, attr->v_a);
    hash = read_value(hash, attr->agreed_value);
    const PaxosProposer *p = &attr->proposer;
    hash = mix(hash, (uint64_t)p->n);
    hash = mix(hash, (uint64_t)p->phase);
    hash = mix(hash, (uint64_t)p->n_a_max);
    hash = read_value(hash, p->value);
    hash = mix(hash, (uint64_t)p->success_count);
    hash = mix(hash, (uint64_t)p->response_count);
    hash = mix(hash, (uint64_t)(uintptr_t)p->responses);
    hash = mix(hash, (uint64_t)p->responses_count);
    for (size_t i = 0; i < p->responses_count; ++i) {
        hash = mix(hash, p->responses[i] ? 1U : 0U);
    }
    hash = mix(hash, (uint64_t)p->session_id);
    hash = read_value(hash, p->initial_value);
    hash = mix(hash, (uint64_t)(uintptr_t)attr->timeout);
    return hash;
}
#endif

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    PaxosSchedule schedule;
    replay_current_step = -1;
    if (paxos_schedule_init(&schedule) != PAXOS_OK) {
        fail("paxos_schedule_init_failed");
    }
    if (!paxos_schedule_consistent(&schedule)) {
        fail("initial_schedule_inconsistent");
    }

    size_t steps = size / PAXOS_SCHEDULE_BYTES_PER_STEP;
    if (steps > PAXOS_SCHEDULE_STEPS) {
        steps = PAXOS_SCHEDULE_STEPS;
    }
    for (size_t i = 0; i < steps; ++i) {
        replay_current_step = (long)i;
        size_t offset = i * PAXOS_SCHEDULE_BYTES_PER_STEP;
        PaxosScheduleEvent event = paxos_schedule_decode(&schedule, data[offset], data[offset + 1]);
#if REPLAY_SNAPSHOTS
        PaxosServerAttribute snapshots[PAXOS_SCHEDULE_NODES];
        const bool *live_before[PAXOS_SCHEDULE_NODES];
        for (size_t n = 0; n < PAXOS_SCHEDULE_NODES; ++n) {
            live_before[n] = schedule.nodes[n].attribute.proposer.responses;
            take_snapshot(&schedule.nodes[n], &snapshots[n]);
        }
#endif
        if (paxos_schedule_step(&schedule, event) != PAXOS_OK) {
            fail("paxos_schedule_step_did_not_return_PAXOS_OK");
        }
        if (!paxos_schedule_consistent(&schedule)) {
            fail("schedule_inconsistent_after_step");
        }
#if REPLAY_SNAPSHOTS
        for (size_t n = 0; n < PAXOS_SCHEDULE_NODES; ++n) {
            const bool *borrowed = snapshots[n].proposer.responses;
            if (borrowed != NULL && borrowed == live_before[n] &&
                schedule.nodes[n].attribute.proposer.responses != live_before[n]) {
                ++replay_stale_snapshot_count;
            }
            replay_snapshot_sink ^= read_snapshot(&snapshots[n]);
            release_snapshot(&snapshots[n]);
        }
#endif
    }

    paxos_schedule_free(&schedule);
    replay_current_step = -1;
    return 0;
}
