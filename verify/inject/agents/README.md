# Agent provenance

## Blind review and attribution (M8)

A fresh reviewer received only [REVIEW_BRIEF.md](review_brief.md), `paxos.c`, `paxos.h`, and `hash.c` under a directory named `case-NN`. The agent wrote hypotheses and, where possible, executable tests. A separate attribution agent ran each available test against the blind input and unmodified `c1/`. A detection required a hypothesis that described the injected fault and a test that distinguished it from the repaired translation. The [cell records](../README.md#outcome-matrix) preserve the review, paired output, and attribution decision.

The reviewers were Claude, OpenAI Codex (GPT family), and Claude Sonnet agents. Claude-run reviews without a per-variant review brief used the shared review brief through an orchestration script outside this repository. The 36 available copies of that brief had identical bytes. [Mapping](mapping.json)

## SPIN (M7)

One agent per variant followed a [per-variant SPIN brief](spin/). Each report identifies the model change, comparison with faulty Go, property checks, and replay where applicable. B1 was classified by source inspection. Claude Sonnet supplied the deciding B4 and C3 property runs. Codex supplied the B4 model and Go exports and an earlier C3 conformance pilot. [Variant model layout](../spin/README.md)

In the copied job briefs, `$REPO` means the reproduction checkout, `$SANDBOX` means a scratch workspace, and `$CASE` means the anonymous case directory. These placeholders replace recorded machine paths. The original SPIN job briefs retain their relative output names. Translate them using the [historical path table](../spin/README.md#historical-paths). The reviewer mapping below is unblinded. Where an arrow appears, the first ID is the original entry in `mapping.json` and the second is the final Sonnet case. The four pairs have identical input bytes. Reviewer and attribution fields come from verdicts where present. Attribution job records identify Codex for the rows marked as such; the Claude Sonnet attributions (A4, T1, T3, V1, X1, X2) are recorded in the project log rather than in the verdict files, which are kept byte for byte. When preparing a fresh review, provide only the four files in the case input.

| Variant | Anonymous case | Reviewer | Attribution | SPIN runner |
| --- | --- | --- | --- | --- |
| [N1](../results/M8/N1/verdict.json) | `case-27` | OpenAI Codex (GPT family) · [brief](review/review_N1.md) | OpenAI Codex (job record) · [brief](attribution/attr_N1.md) | N/A |
| [A1](../results/M8/A1/verdict.json) | `case-04` | Claude · shared brief | OpenAI Codex (job record) · [brief](attribution/attr_A1.md) | N/A |
| [A2](../results/M8/A2/verdict.json) | `case-11` | Claude · shared brief | OpenAI Codex (job record) · [brief](attribution/attr_A2.md) | N/A |
| [A3](../results/M8/A3/verdict.json) | `case-19` | Claude · shared brief | OpenAI Codex (job record) · [brief](attribution/attr_A3.md) | N/A |
| [A4](../results/M8/A4/verdict.json) | `case-02` | Claude · shared brief | Claude Sonnet · [brief](attribution/attr_A4.md) | N/A |
| [T1](../results/M8/T1/verdict.json) | `case-08` | Claude · shared brief | Claude Sonnet · [brief](attribution/attr_T1.md) | N/A |
| [T2](../results/M8/T2/verdict.json) | `case-15` | Claude · shared brief | OpenAI Codex (job record) · [brief](attribution/attr_T2.md) | N/A |
| [T3](../results/M8/T3/verdict.json) | `case-23` → `case-35` | Claude Sonnet · [brief](review/review_T3.md) | Claude Sonnet · [brief](attribution/attr_T3.md) | N/A |
| [T4](../results/M8/T4/verdict.json) | `case-31` | OpenAI Codex (GPT family) · [brief](review/review_T4.md) | OpenAI Codex (job record) · [brief](attribution/attr_T4.md) | N/A |
| [B1](../results/M8/B1/verdict.json) | `case-01` | Claude · shared brief | OpenAI Codex (job record) · [brief](attribution/attr_B1.md) | OpenAI Codex (source inspection) · [brief](spin/B1.md) |
| [B2](../results/M8/B2/verdict.json) | `case-20` | Claude · shared brief | OpenAI Codex (job record) · [brief](attribution/attr_B2.md) | OpenAI Codex · [brief](spin/B2.md) |
| [B3](../results/M8/B3/verdict.json) | `case-29` | OpenAI Codex (GPT family) · [brief](review/review_B3.md) | OpenAI Codex (job record) · [brief](attribution/attr_B3.md) | OpenAI Codex · [brief](spin/B3.md) |
| [B4](../results/M8/B4/verdict.json) | `case-25` | OpenAI Codex (GPT family) · [brief](review/review_B4.md) | OpenAI Codex (job record) · [brief](attribution/attr_B4.md) | Claude Sonnet · [brief](spin/B4.md) |
| [C1](../results/M8/C1/verdict.json) | `case-32` | OpenAI Codex (GPT family) · [brief](review/review_C1.md) | OpenAI Codex (job record) · [brief](attribution/attr_C1.md) | OpenAI Codex · [brief](spin/C1.md) |
| [C2](../results/M8/C2/verdict.json) | `case-24` | OpenAI Codex (GPT family) · [brief](review/review_C2.md) | OpenAI Codex (job record) · [brief](attribution/attr_C2.md) | OpenAI Codex · [brief](spin/C2.md) |
| [C3](../results/M8/C3/verdict.json) | `case-28` | OpenAI Codex (GPT family) · [brief](review/review_C3.md) | OpenAI Codex (job record) · [brief](attribution/attr_C3.md) | Claude Sonnet · [brief](spin/C3.md) |
| [V1](../results/M8/V1/verdict.json) | `case-21` → `case-33` | Claude Sonnet · [brief](review/review_V1.md) | Claude Sonnet · [brief](attribution/attr_V1.md) | OpenAI Codex · [brief](spin/V1.md) |
| [D1](../results/M8/D1/verdict.json) | `case-30` | OpenAI Codex (GPT family) · [brief](review/review_D1.md) | OpenAI Codex (job record) · [brief](attribution/attr_D1.md) | OpenAI Codex · [brief](spin/D1.md) |
| [X1](../results/M8/X1/verdict.json) | `case-26` → `case-36` | Claude Sonnet · [brief](review/review_X1.md) | Claude Sonnet · [brief](attribution/attr_X1.md) | OpenAI Codex · [brief](spin/X1.md) |
| [X2](../results/M8/X2/verdict.json) | `case-22` → `case-34` | Claude Sonnet · [brief](review/review_X2.md) | Claude Sonnet · [brief](attribution/attr_X2.md) | N/A |

## Stage the exact blind input

Use the [staging recipe](staging.md) from a separate reproduction copy. It selects files from the variant metadata, reconstructs the uninstrumented C source, and verifies all three source hashes against the original blind input. Give the reviewer only the resulting case directory. The corpus used for mechanical attribution is in each cell’s `review/tests/`. Keep the reviewer phase blind to the original reports, variant names, baseline comparisons, and this mapping.
