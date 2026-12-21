# repair-review

Follow up on upheld Parley findings with targeted mutation checks against the reviewed Git index.

Use this alongside a completed ctxcat/Parley review. Every finding stays open for human review, including when all selected edits fail.

## Build and test

Use a C99 compiler, GNU Make, Git and built
[repair-lang](https://github.com/MavenRain/repair-lang) and
[Errand](https://github.com/MavenRain/errand-lang) compilers.
See [tested versions and prerequisites](core/README.md#build-and-replay).
The defaults use `../repair-lang/build/langc` and `$HOME/.local/bin/langc`.

```text
make check
make check-sanitize
build/repair-review --help
```

Set `REPAIR=/absolute/path/to/repair/langc` and
`ERRAND=/absolute/path/to/errand/langc` on make commands for other layouts.
Optional `make install` creates a new symlink in `$HOME/.local/bin`.
Choose another directory with `BINDIR`. Keep the checkout and build in place.

## Follow up on a Parley finding

Run your usual ctxcat/Parley process. The local test suite runs without a review service. This companion consumes
its data locally. It cannot authenticate the reviewer. Keep the packet
private because it contains the staged diff and reviewer text.

1. Before starting the review, run `build/repair-review pin --staged REPO`.
   Keep the returned `repair-review-pin-v1` object as `pin`.
2. Review that same staged snapshot. Retain the actual ctxcat index and
   final Parley result. Complete pending requests first. Restart on a new
   snapshot if anything has been staged since the pin.
3. Save one JSON object with fields `pin`, `index` and `result`. The
   second field is the full pre-index, including `diffText`, `changedFiles`
   and `reviewSliceStart`. The third is the completed result with its
   original findings, votes, escalations, survivors and audit. For the
   current-session binding in ctxcat-parley's `CODEX.md`, the corresponding
   values are `load("oo").args.index` and `load("ooResult")`. Serialize
   the three objects as data and omit the executable workflow body.
4. Choose the numeric ID of an upheld survivor and the unchanged check
   that expresses the requirement. A finding by itself supplies no law.

### Investigate a finding

For a review of `test/workflows/weak.lang` staged as `admission.lang`
with an upheld finding numbered 0 on the `admits` line, run

```text
build/repair-review --staged REPO --file admission.lang --parley PACKET.json --finding 0 --def admits --law atLimit
```

Omit both `--def` and the check to record an open obligation without
trials. Use the same compiler options as `repair-mutate` for Rust, Errand
or Payoff. The report preserves the original reliability text, including
any single-reviewer label. It also includes the reviewer evidence, line
range, `coverageVerified` flag and `closed: false`.

The companion checks the whole fenced staged diff, bundle identity,
window evidence, finding and survivor identity, vote, severity and
quoted source lines. High and critical findings require a supporting
critic response. The snippet must quote the full new-file lines in its
range (up to 25 lines), optionally with diff markers. Trials can edit
only added lines in that range. Off-bundle findings and mechanical
tripwires are outside this profile. Incomplete coverage, missing checks
or a failing control leave the finding open. A stale or inconsistent
packet can be refused before a report exists. Keep every original
finding and gap in the review, including any the companion cannot bind.

### Where it fits in review

If a check misses an edit, first decide whether the edit is equivalent
under the requirement. For a real difference, write a regression check,
reproduce the problem and verify the fix independently. Re-pin and review
the updated index. Never replace the original reliability line with a
mutation result. For Rust use only trusted, standalone source and a
trusted absolute `--rustc` path. The compiled test runs with your privileges.

For an offline example see the [C integration test](test/check.c). It
builds a temporary Git index, records a pin and exercises complete, stale,
overturned and incomplete review packets.

## Interpreting a run

Exit 0 means all selected edits were killed, 1 means some survived and 2 means incomplete or refused.
Each control and trial runs twice. An unrelated failure or disagreement
leaves the trial unresolved. The result covers only the specified checks
and edit set. Read the [report and scope notes](core/README.md#reading-the-result)
before using it to make a decision.

Save JSON stdout separately from stderr. Use fresh, private paths for
`--evidence`. Replay evidence with `build/langc check --json FILE`.
Replay checks the decision given the recorded observations. Rerun the
original checks to verify those observations. No input file is rewritten
or staged.

## Related tools

[repair-mutate](https://github.com/MavenRain/repair-mutate), [repair-library](https://github.com/MavenRain/repair-library), [repair-suggest](https://github.com/MavenRain/repair-suggest).

Available under [MIT](LICENSE-MIT) or [Apache-2.0](LICENSE-APACHE).
[Sponsor MavenRain](https://github.com/sponsors/MavenRain).
