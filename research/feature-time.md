# Time per feature: when it grew and why

Date: 2026-12-22. Scope: find, with numbers, when the wall time of a feature grew and what caused it. The sources are
main's git history, the sizes of the rule documents at each day's last commit, the saved `make test` logs, and the
Claude Code transcripts of this repository: 37 sessions and 1,525 sub-agents, 2026-11-12 to 2026-12-22. Nothing was
built or run. Section 1 defines the units. Section 2 gives the timeline. Section 3 names the change points. Section 4
shows where a stack's time goes. Section 5 ranks the causes by their cost per feature. Section 6 lists what is the
user's to decide. Section 7 describes the method and its limits.

## Summary

- **Agent time per plan grew about 3.5 times in one week, 2026-11-30 to 12-06.** A plan cost about 0.8 agent-hours
  until 11-29 (worker 0.57 h, plan drafting 0.24 h). From 11-30 to 12-08 it cost 2.8 hours, and 2.4 from 12-09 to
  12-20. A stack of plans, net of the time it waited on the user, went from a median of 2.5 hours to 9 to 12.
- **Full `make test` runs explain most of the jump.** Workers ran the full suite as often as before, 2.4 to 4.5 times
  per plan. But one run went from 1 to 3 minutes (until 11-29) to 13 minutes on 12-02, 20 on 12-04, and 26 to 48 from
  12-06. Full-run hours per merged plan rose from 0.1 to 1.2. A full run was in flight during 40 to 61 % of all busy
  time in December, against 2 to 11 % in November.
- **Two changes made each run longer.** The accuracy series (11-30 to 12-03) made each check about 2.5 times slower: the
  checks grew by 23 %, the run time by 3.2 times. The debug_checked compiler, at `-O0` with ASan and UBSan, multiplied
  the extra work each compile now does. Then on 12-05 std's tests went from 1 configuration to 13, about 25 serial
  minutes more.
- **A stack no longer fits in one of the user's sittings.** The user writes in two windows a day, 05–09 and 17–22. The
  median gap between sittings is 8.7 hours. In November a stack's agent work, 1 to 3 hours, was shorter than a
  sitting, so the user's replies set the pace. Now the work takes 9 to 12 hours. Even with instant replies, a stack
  crosses at least one gap, and each stop after a run adds another. That turns a day into two.
- **Review depth, plan length and rule size did not grow the time.** Review agents took 0.07 to 0.17 hours per worker
  throughout. Plans stayed at a median of 420 to 650 lines. Model latency per turn stayed at 2 to 4 seconds.
- **The fixes of 2026-12-21 and 12-22 remove most of the test cost.** The first chain after them, five plans of the
  lane-type redo, took 6.7 hours of wall time including one 28-minute full run. Per plan, that is close to November's
  pace. The causes that remain are the per-plan overhead of chains, the stops for the user, the lock and the builds.

## 1. Units

Three units appear in this report:

- A **plan** is one `plans/<slug>.md`, one branch and one merge into main. 301 merges exist.
- A **stack** is the set of branches that one `merge.sh` run merges, found as merges less than 15 minutes apart. 66
  stacks have a known start. A stack's start is the earliest start of its plans: the first plan agent, the plan's commit or the
  first worker, whichever came first.
- A **feature** is what the user asked for. It is one stack or several, sometimes after a research report.

Times are in CET. Agent time counts only the minutes an agent worked or had a tool call in flight. Gaps of more than 20
minutes with nothing in flight are left out, so a worker resumed a day later does not count the day.

## 2. Timeline

### 2.1 Per week

The weeks start on Monday. "Stack minus user waits" subtracts two kinds of gap. In the first, no agent ran and the next
event was a user message. In the second, an `AskUserQuestion` was open. "Worker active per plan" sums all workers' active hours, follow-up
workers included, over the plans merged that week.

| Week of | Plans merged | Stack: start to merge, h | Stack minus user waits, h | Worker active per plan, h | Of it full `make test`, h | Full runs per plan | Full run, min | Lock wait per plan, h | Review per worker, h | Tests |
|---|---|---|---|---|---|---|---|---|---|---|
| 11-09 | 21 | 5.3 | 1.2 | 0.23 | 0.00 | 0.3 | 2.4 | 0 | 0.10 | 195 |
| 11-16 | 28 | 16.9 | 2.6 | 0.85 | 0.02 | 2.4 | 1.6 | 0 | 0.17 | 274 |
| 11-23 | 47 | 19.9 | 3.1 | 0.53 | 0.05 | 4.5 | 2.0 | 0 | 0.17 | 336 |
| 11-30 | 73 | 13.0 | 11.6 | 1.62 | 0.61 | 2.8 | 13.8 | 0.14 | 0.14 | 454 |
| 12-07 | 64 | 19.6 | 8.8 | 1.83 | 1.00 | 2.4 | 26.0 | 0.39 | 0.07 | 488 |
| 12-14 | 49 | 17.8 | 9.2 | 2.68 | 0.88 | 3.4 | 22.4 | 0.77 | 0.08 | 559 |
| 12-21 | 17 | 16.9 | 11.9 | 1.05 | 0.38 | 2.0 | 27.6 | 0.28 | 0.14 | 572 |

"Tests" counts the `tests/run`, `tests/errors` and `tests/diagnostics` directories and the `tests/project` scripts on
main at the week's end. The week of 12-21 has two days. Its stacks still include the first lane-type chain, built under
the old rules.

The span of a stack barely changed: 13 to 20 hours since mid-November. What filled it changed. In November the span was
mostly waiting on the user, with 1 to 3 agent-hours of work. From 11-30 the work alone took 9 to 12 hours.

### 2.2 Per era

The same data in four eras, as means per merged plan:

| Era | Plans | Worker active | Full `make test` | Builds, targeted checks | Poll loops | Review | Worker's own work | Plan drafting | Coordinator's full runs | Lock wait |
|---|---|---|---|---|---|---|---|---|---|---|
| 11-12 to 11-29 | 94 | 0.57 | 0.03 | 0.15 | 0.01 | 0.16 | 0.22 | 0.24 | 0.03 | 0 |
| 11-30 to 12-08 | 74 | 2.32 | 1.04 | 0.33 | 0.19 | 0.18 | 0.59 | 0.52 | 0.07 | 0.27 |
| 12-09 to 12-20 | 112 | 1.73 | 0.67 | 0.35 | 0.26 | 0.12 | 0.33 | 0.42 | 0.24 | 0.48 |
| 12-21 to 12-22 | 17 | 1.05 | 0.38 | 0.19 | 0.14 | 0.11 | 0.23 | 0.17 | 0.03 | 0.25 |

All figures are hours. The worker's active time splits into the columns after it. Each minute goes to the first
of these that was in flight: a full run, builds and targeted checks, poll loops, review agents. "Own work"
is the rest: reading, editing, committing. Lock wait overlaps the test and build columns. Poll loops mostly wait for a
background test's log.

### 2.3 The suite's duration

A full run's median duration, from the transcripts, and the check count its last line printed:

| Days | Full run, median | Checks | What changed |
|---|---|---|---|
| 11-13 to 11-25 | 1 to 2 min | 167 to 344 | |
| 11-26 to 11-29 | 2 to 2.7 min | 362 to 403 | |
| 11-30 | 4.2 min | 413 | guard v2, 16 GB VM |
| 12-01 to 12-03 | 7 to 14 min | 441 to 518 | accuracy series |
| 12-04 to 12-05 | 20 min | 521 to 541 | libclang for every C question; std in 13 configurations |
| 12-06 to 12-08 | 28 to 48 min | 549 to 579 | |
| 12-09 to 12-12 | about 20 min | 585 to 608 | checks run 4 at a time |
| 12-13 to 12-21 | 19 to 30 min | 606 to 719 | API, doc-comment and formatter checks |
| 12-22 | 9 min; 28 min sanitized | 720 | release compiler, cache, `-O1` |

The saved logs from 12-13 on agree: 19.2 minutes on 12-13, 29.6 on 12-21. The suite grew by about 1.2 minutes a day in
that time, with no change to how it ran.

## 3. Change points

### 3.1 The jump: 2026-11-30 to 12-06

Time per plan jumped in one week. The data shows it directly:

- Full-run hours per merged plan rose from 0.11–0.17 to 0.67, then to 1.2.
- Full runs per plan did not rise: 2.4 to 4.5 before, 2.4 to 3.4 after. Each run took longer.
- Agents were busy 2 to 10 hours a day until 11-30, and mostly 10 to 25 hours a day after. The machine was rarely
  idle.

Several changes coincide with it. The transcripts measure their sum, not their shares, so this list is correlation:

- **The accuracy series**, on branches from 11-30, merged 12-03. It was the user's request of 11-30 for exact
  information. It added 25,828 lines to `src/`, 98 tests, and C compiler and libclang calls to each compile. Examples
  are "Let the C compiler decide which lines #if keeps" and "Ask the C compiler and the driver's processes for the facts
  they hold". From 11-30 to 12-03 the checks grew 23 % and a run grew 3.2 times. Each check thus cost about 2.5 times
  more.
- **The sanitized `-O0` compiler.** It was there from the first day, so it did not change. But it multiplied the new
  work: research/test-time.md measured it 4 to 11.5 times slower than release on the same checks.
- **std's 13 configurations**, 12-05. The UBSan, wider-instruction-set, no-run-time-SIMD and QEMU runs made std's check
  29.5 serial minutes, measured on 12-21. Runs went from 20 to 28–48 minutes.
- **The guard and `heavy.lock`**, 11-28 to 11-30, after three WSL crashes. One heavy job at a time, machine-wide.
  Workers had to check that no other make, cove or clang ran before starting one. The lock waits below are measured.
  Whether the guard's page-cache evictions slowed runs was not measured.
- **Chains got longer and ran unattended.** On 11-29 the user asked to batch questions until the end of a run. The
  accuracy series was 29 plans. Throughput rose to 73 merges a week, but each plan now ran the full suite on a slower
  compiler.

### 3.2 Parallel workers: 2026-12-09

On 12-09 the user asked for 2 to 3 workers at once, and `tests/run.sh` started running 4 checks at once. The run
dropped from 48 to about 20 minutes. But the workers queued on `heavy.lock`. The lock was held 56 to 64 hours a week, 8
to 9 hours a day. Lock wait per plan rose from 0.14 hours to 0.77, as reconstructed in section 7.

### 3.3 Creep: 2026-12-13 to 12-21

The suite grew from 606 to 719 checks, and a run from 19 to 30 minutes. New checks include the API reference, the
doc-comment layouts, the style check and the formatter's tests. `test_vscode.sh` alone took 8.3 to 9.3 minutes. Docs
files touched per plan rose from 5 (November) to 10–11, after the docs split into 211 pages on 12-12.

### 3.4 One-off costs

Two costs came once, from defects in the process:

- **Stuck wait loops.** A `pgrep -f` inside an `until` loop matches its own shell and never ends. 14 such loops ran
  from 11-30 to 12-09, for 122 agent-hours in all, one for 38.6 hours. The rule against them came on 12-09, and none
  ran after it.
- **The lane-type generics redo.** The first chain, 4 plans, took about 11.5 hours of sequential workers and a 2.2-hour
  fix and restack. Review kept finding missed call sites, so the user had it redone. The redo, 5 plans, took 6.7 hours
  of wall time. Follow-up fold and fix workers took 23 hours in the week of 12-14, 21 % on top of the implement
  workers' 108.

### 3.5 What did not change

Some suspects stayed flat, as the transcripts show:

- **Review.** Workers spawned 2 to 3 reviewers in 1 to 2 rounds throughout. Reviewer time per worker stayed at 0.07 to
  0.17 hours.
- **Plan length.** The median plan had 416 to 645 lines in every week. Plan drafting took 0.2 to 0.67 hours per plan.
- **Rules to read.** `CLAUDE.md` reached 129 KB on 11-28 and was split on 11-29. Today agents read `CLAUDE.md` (14.6
  KB), `tests/CLAUDE.md` (12 KB), `docs/conventions.md` (35 KB), `WRITING.md` (9 KB) and their stage of
  `ARCHITECTURE.md` (238 KB in all). They also read the ssot area files, 637 KB in 103 files, and about 60 KB of skills.
  Yet the model's median latency per turn stayed at 2.2 to 3.6 seconds. A worker's own work stayed at 0.2 to 0.6 hours.
  Tool calls per worker doubled, from 50–89 to 122–178, which fits the larger docs duties.

## 4. Where a stack's time goes

The user writes in two windows a day. Of 762 user messages, most fall between 05:00 and 09:00 or between 17:00 and
22:00. The messages form 82 sittings, with a median length of 1.6 hours and a median gap of 8.7 hours between them.

A stack's medians, by era:

| Era | Stacks | Plans | Start to merge, h | Waiting on the user, h | Rest, h | Own agents active, h |
|---|---|---|---|---|---|---|
| until 11-29 | 27 | 2 | 11.5 | 8.2 | 2.5 | 1.3 |
| 11-30 to 12-08 | 10 | 5 | 13.0 | 6.4 | 11.6 | 8.5 |
| 12-09 to 12-20 | 17 | 2 | 19.6 | 8.1 | 8.8 | 5.8 |

"Rest" is the span less the user waits. It is more than the stack's own agents' active time, since other stacks' work
ran alongside and queued with it. In November, 2.5 hours fit inside one sitting, and the user's wait was the night or
the workday. Since 11-30, the work takes longer than a sitting, so a stack touches 2 to 3 sittings. Each stop for a
question, an approval or a review after a run waits for the next one, about 8.7 hours later.

Default and named arguments shows the pattern, 12-13 to 12-15:

- 20:31 to 21:56: survey and two plans.
- 21:56 to about 01:00: both workers. The default-arguments worker ran the full suite twice, in 1.2 active hours. The
  named-arguments worker ran it 14 times, counting its later fixes: 4.7 of its 6.3 active hours.
- 12-14, 19:51 to 22:37: review and fixes, after the user's evening reply.
- 12-15, 04:26: merged, 31.6 hours after the start, with about 8.5 hours of agent work.

Defer, on 11-28, took 6.1 hours from plan to merge, with 0.33 hours of worker time.

## 5. Causes ranked by hours per feature

The costs below are for a feature of one stack of 3 plans, the recent median being 2.5. "Before" is measured over 12-09
to 12-20. "After" estimates the cost under the rules and tools of 12-21 and 12-22. Only 12 workers ran under those, so
treat the "after" figures as rough. The rows overlap in places: a worker's builds also count in its fixed cost, so the
column does not add up to a total.

| # | Cause | Before, h | After, h | Cheapest change that removes most of what is left | User decision? |
|---|---|---|---|---|---|
| 1 | Full `make test` runs, restack runs and the polls waiting on them | 3.5 | 0.6 | Land std-fast-matrix; let the cache skip reruns | partly |
| 2 | Stops for the user between runs | 8 to 9 of wall time | the same, unless the stops move | The orchestrator holds its own questions to the end too, and runs to merge-ready | no |
| 3 | Fixed cost of each plan in a chain | 3 | 2 to 3 | Cut what each plan pays (drafting, start-up, docs), not the number of plans | no |
| 4 | `heavy.lock` waits | 1.4 | 0.75 | Lock only full runs; admit builds and targeted checks by memory | yes |
| 5 | Builds and targeted checks | 1.0 | 0.6 | Iterate on the release compiler; build debug_checked once | no |
| 6 | Rework after late review findings | 1.4 on average, 13 once | lower | Name every consumer of a changed rule in the plan | adopted |
| 7 | Review rounds | 0.4 to 0.6 | 0.4 | None: up to three rounds is the user's rule | no |
| 8 | Docs duties per plan | 0.3 to 0.5 | the same | Docs for a chain on its last branch | yes |
| 9 | Stuck wait loops | 0 since 12-09 | 0 | Done | no |

### 5.1 Full runs

Before: 0.67 hours in workers, 0.24 in restack runs and 0.26 in poll loops per plan, so about 3.5 hours per feature.
The 12-21 decisions run the full suite once per feature, on the release compiler. They run the sanitized suite once
per stack. Together that is about 9 plus 28 minutes. The cache makes a rerun after a docs-only fix take seconds.
std-fast-matrix, now being implemented, cuts std's 14 configurations to 4 in the fast tier.

The sanitized run is now the largest test item per feature. Skipping it for stacks that change no `src/` would be the
next saving. That is the user's call.

### 5.2 Stops for the user

This is wall time, not agent time, and the largest part of a stack's span: a median of 8.1 hours from 12-09 to 12-20.
It comes from the sittings, not from slow answers. A stop placed after a long run costs a gap of about 8.7 hours.

The user decided on 12-21 that plans flow into implementation without approval, and questions already wait until the
end. The stops that remain come from the orchestrator: in the session of 12-21 and 12-22 it stopped mid-chain to ask
about a plan, a build flag and a scheduling choice. Holding the orchestrator's own questions to the end too, and running
the chain to a merge-ready tip, leaves one stop per feature, the review of the finished stack. A stack of about 4
agent-hours then fits in one evening.

### 5.3 Fixed cost per plan

Each plan pays for a plan agent (0.42 hours), a worker's start, a review, the commit structure and its docs. Plans of a
dependent chain run one after another, and since 12-21 plan N+1 is written only once plan N is implemented. The five
plans of the redo took 1.3 hours each in wall time, for code whose design was already worked out. How a feature splits into
plans is the orchestrator's choice. Drafting a later plan only as an outline until the plan it builds on is implemented
is the user's rule, from the lane-type lesson: it keeps reviews from finding blocking items without end and fixes from
being patched in. The saving here is in what each plan pays, not in fewer plans.

### 5.4 The lock

`heavy.lock` serializes every heavy job across all workers: builds, targeted checks and full runs. Hold times scale
with the run, so the shorter runs of 12-22 should cut the waits in about the same ratio. `tests/run.sh` now admits
checks by memory itself. Taking only full runs under the lock, and letting builds and single checks run by memory,
removes most of the rest. The guard and the lock are the user's rules from the WSL crashes.

### 5.5 Builds and targeted checks

A worker's iterations build and run the debug_checked compiler, which `make` builds by default. That compiler is 4 to
11.5 times slower than release on the same checks. It is now built at `-O1`, which makes its build slower. Workers
could iterate on `make PROFILE=release` and build debug_checked once, for the stack's `make test-checked`. This is a
brief for the workers, not a user rule.

### 5.6 Rework, review and docs

Rework cost about 13 agent-hours on the lane-type chain. Follow-up workers added 0.47 hours per plan in the week of
12-14. The user adopted "integrate, not patch" on 12-21 against it.
Review costs little in itself. Before 12-21, each round was followed by a full run, which section 5.1 counts.

Review rounds are up to three per change, down from five, as the audit skill caps them. An earlier note in the
orchestrator's memory said one round; the user never set one, and the note was corrected on 12-22.

Docs duties doubled per plan: from 5 doc files to 10–11. They cost a few tenths of an hour per plan, and each docs fix
reruns the documents' checks. Writing a chain's docs once, on its last branch, would cut them.

## 6. Decisions for the user

1. **The lock.** Should `heavy.lock` cover only full runs, with builds and targeted checks admitted by memory as
   `tests/run.sh` already does?
2. **The sanitized run.** Should a stack that changes no `src/` skip `make test-checked`?
3. **Docs per chain.** May a chain's docs land once, on its last branch, rather than on every branch?

Three items of the first draft were not the user's to decide. Questions already wait until the end, and the
orchestrator must keep to that as well. How a feature splits into plans is the orchestrator's choice. Review rounds are
up to three.

## 7. Method and limits

The scripts are in the session scratchpad, `/tmp/claude-1000/s/102216236148/scratchpad/feature-time/`:

- `git_features.py`: per merge, the plan's commit, the branch's commits, and its lines in `src/`, docs and tests.
- `sizes.py`: per day, the test counts and rule-document sizes.
- `parse_transcripts.py`: reads every transcript once and keeps its tool calls, their ends, and the background-task
  notifications that end a background call.
- `agents.py`, `worker_split.py`, `phases.py`, `stack_fill.py`, `timeline.py`, `lock.py`, `summary.py`: the tables.

Limits of the method:

- Commands are sorted by pattern. A full run is a `make test`, `tests/run.sh` or `guarded-test.sh` call of at least two
  minutes, counting the wait from a background start to its notification.
- Lock waits are reconstructed, not logged. Holders of a lock run one at a time, so sorted by end, each held it from
  the later of its start and the previous holder's end. Jobs on other lock paths or outside the transcripts are missed.
- "Waiting on the user" counts gaps where no agent ran and the next event was a user message, plus open
  `AskUserQuestion` calls. It includes nights and workdays.
- Agents are tied to plans by the slugs their prompts name. 245 of 301 merges got one. The earliest stacks, before
  11-12, have no transcripts.
- The split of 3.1 between the accuracy series and the sanitized compiler is inferred from check counts and run times.
  Per-check times exist only from 12-13 on.
- Post-fix figures rest on 2 days and 12 workers.
