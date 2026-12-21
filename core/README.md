# Shared runner and evidence format

This directory is the shared source for
[repair-mutate](https://github.com/MavenRain/repair-mutate),
[repair-review](https://github.com/MavenRain/repair-review),
[repair-library](https://github.com/MavenRain/repair-library) and
[repair-suggest](https://github.com/MavenRain/repair-suggest).
The commands share a scanner, bounded child processes, native check
classification, and checked repair-lang policies. Each repository builds
without fetching another command.

Maintain the common sources in `repair-mutate/core`. Vendor that tree intact
into the other commands. Compare `git rev-parse HEAD:core` in each checkout
to verify a matching snapshot. The JSON reader, digest implementation and
embedding utility derive from
[repair-lang](https://github.com/MavenRain/repair-lang/tree/e1d3c0f03afa8aaaf092921dc4f5976647b1f8f5).
The licenses are in the repository root.

## Reading the result

| Exit | `repair-mutation-v1` and `repair-review-v1` | `repair-proposal-v1` |
|---|---|---|
| 0 | `all-killed` | `unique` |
| 1 | `survivors` | `ambiguous` or `no-match` |
| 2 | `incomplete` or a refused invocation | `incomplete` or a refused invocation |

Read the status and exit code together. Invalid input, failed preconditions
and output errors can produce only a diagnostic. A refusal is never a
clean run. A requested evidence file may remain if a later output fails.

- `source` identifies the original file. `index` identifies a staged
  snapshot. For projects, `entry`, `files` and `manifest` describe the
  frozen inputs. `claims` lists the selected checks.
- `control` and each row's `runs` contain two independent invocations.
  Mutation needs two passing controls. Proposal search needs two failures
  of the same named claim. Only a named endpoint mismatch or the selected
  failing Rust test on both runs counts as a counterexample. Unrelated
  refusals, build errors, filtered tests, disagreement and process limits
  are unresolved. Even one unresolved row prevents selection.
- `mutants` or `candidates` record each changed file digest, verdict and
  edits. Each edit names its definition and token family. `site` is the
  zero-based byte offset into the original source. Lines and byte columns
  are one-based. `selected` is the unique passing source digest, if any.
- `evidence` hashes the generated repair-lang source. The
  [mutation](workflows/mutation.lang), [review](workflows/review.lang)
  and [proposal](workflows/proposal.lang) laws check how the host
  classifies repeated observations. Replay with `build/langc check --json`
  on the file saved by `--evidence`. The digest comments identify the
  inputs. A replay proves the decisions for the supplied observations.
  Rerun the original command to reproduce the observations. Review the
  diff and run independent tests before accepting a proposal.

## Scope and verification

Choose simple named implementation bodies and separate, unchanged claims.
The scanner recognizes a bounded token profile. It does not perform name
resolution or prove that a test covers the intended behavior. Inspect the
selected sites and keep tests, expected results and shared test helpers out
of the target set. Only direct `Path` or `PathP` conclusions count as laws.
Multiple `--law` arguments allow a counterexample at any listed claim.
The compiler checks the whole input. Prefer one typed compound observation
for related cases with the same assumptions.

- `--def`, `--law` and `--at` can repeat. Each definition must contribute a
  selected site. `--at` restricts the search to exact original byte offsets.
  `--pair` requires exactly two sites. The limits are 16 definitions, 16
  laws, 32 sites, 96 alternatives and 256 KiB per file.
- Automatic edits cover repair-lang comparisons, predicates, flags and
  0/1 boundaries, Errand integer comparisons, arithmetic and booleans,
  Payoff ordering tags and neighboring decimal literals in either adapter.
  Rust covers comparisons, booleans, simple arithmetic, subtraction methods
  and 0/1 boundaries. Library expression edits require simple one-line
  operands. A token change can be ill-typed.
- The Rust profile targets ordinary top-level functions in standalone
  files. Attributed targets, generic targets, lifetimes, macros in the
  target, Cargo workspaces and module resolution are outside this profile.
  The guest profile accepts standalone files and the Errand import form
  described in [repair-suggest](https://github.com/MavenRain/repair-suggest). Use simple ASCII names and repository-relative paths.
- The [Errand worker](workflows/runner.lang) passes arguments directly
  to each process. Each child has a 30-second deadline, 2 MiB of stdout
  and 256 KiB of stderr. Git output, the Parley packet and the JSON parser
  also have finite bounds. Narrow a large input before retrying.


## Build and replay

Use the compilers from [repair-lang](https://github.com/MavenRain/repair-lang/tree/e1d3c0f03afa8aaaf092921dc4f5976647b1f8f5)
and [errand-lang](https://github.com/MavenRain/errand-lang/tree/2d780b6979a82f694330d180a5b9863e51c69ec1).
Follow each project's build instructions, including TinyCC and the Errand
runtime. Provide the two executables as absolute paths in make variables
`REPAIR` and `ERRAND`. Use the same settings for subsequent make invocations.
The target `build/langc` links to the repair checker. Keep the compiler and
build directories available at runtime.

Use a trusted checkout with a C99 compiler, GNU Make and Git at
`/usr/bin/git`. The runner enforces process and output limits. Treat
compilers, native tests and input projects as trusted code. No operating
system sandbox is provided by these tools.
