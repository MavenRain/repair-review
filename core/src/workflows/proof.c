/* Bind the host decisions to the checked policy. The guest validates the
   table over observed states. It never asserts that an external tool ran. */
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#include "workflows/workflow.h"
#include "workflow-policy.inc"

static const char *fact(Observation obs) {
  switch (obs) {
    case PASS: return "acceptedCheck";
    case FAIL: return "counterexample";
    case OPEN: return "inconclusive";
  }
  return "invalid";
}

static void repeat(FILE *f, const Row *r) {
  fprintf(f, "(pair %s %s)", fact(r->readings[0].state), fact(r->readings[1].state));
}

static int proof_input(const Session *s, FILE *f) {
  unsigned i;
  int ok;
  fprintf(f, "-- %s %s %s\n-- source %s\n", s->opts.mode == REVIEW ? "review" :
          s->opts.mode == PROPOSE ? "proposal" : "mutation",
          language_name(s->opts.lang), rule_name(s->opts.rule), s->base.source.tag);
  if (s->opts.repo) fprintf(f, "-- index %s\n", s->base.index.tag);
  if (s->opts.entry) fprintf(f, "-- manifest %s\n", s->inputs.manifest.tag);
  if (s->opts.mode == REVIEW)
    fprintf(f, "-- packet %s finding %u\n", s->review.receipt.tag, s->opts.finding);
  for (i = 0; i < s->opts.checks; ++i) fprintf(f, "-- claim %s\n", s->opts.laws[i]);
  ok = fwrite(domain_source, 1, domain_source_len, f) == domain_source_len;
  if (s->opts.rule != GENERAL) {
    Buffer reference = rule_source(s->opts.rule);
    fprintf(f, "\n-- reference %s\n", digest(reference).tag);
    ok = ok && reference.len && fwrite(reference.data, 1, reference.len, f) == reference.len;
  }
  for (i = 0; i < s->schedule.used; ++i) {
    const Row *r = &s->rows[i];
    const char *expect = r->verdict == KILLED ? "killedMutant" :
                         r->verdict == SURVIVED ? "survivor" : "unresolvedTrial";
    fprintf(f, "\n-- %s\ndef trial%u : Trial := pair ", s->schedule.plans[i].digest.tag, i);
    repeat(f, &s->control);
    fputc(' ', f);
    repeat(f, r);
    if (s->opts.mode == PROPOSE) {
      expect = r->verdict == KILLED ? "refutedEdit" :
               r->verdict == SURVIVED ? "promising" : "openEdit";
      fprintf(f, "\nlaw def candidateRow%u : Path CandidateResult (candidateResult trial%u) %s := refl\n",
              i, i, expect);
    } else {
      fprintf(f, "\nlaw def mutationRow%u : Path MutationVerdict (mutationVerdict trial%u) %s := refl\n",
              i, i, expect);
    }
  }
  fputs("\ndef observedTrials : List Trial :=\n  ", f);
  for (i = 0; i < s->schedule.used; ++i) fprintf(f, "(cons trial%u ", i);
  fputs("nil", f);
  for (i = 0; i < s->schedule.used; ++i) fputc(')', f);
  fprintf(f, "\n\ndef expectedTotals : TrialTotals := pair %u (pair %u %u)\n",
          s->killed, s->survived, s->unknown);
  if (s->opts.mode == PROPOSE) {
    const char *count = s->unknown ? "none" : s->survived > 1 ? "(some 2)" :
                        s->survived ? "(some 1)" : "(some 0)";
    fprintf(f, "law def proposalTable : Path (Prod TrialTotals CandidateCount)\n"
               "  (pair (countTrials observedTrials) (countCandidates (map candidateResult observedTrials)))\n"
               "  (pair expectedTotals %s) := refl\n", count);
  } else {
    const Review *r = &s->review;
    int review = s->opts.mode == REVIEW;
    const char *state = (review && (!r->complete || !r->bound || !r->control_ok)) ||
      !s->schedule.used || s->unknown ? "openReview" :
      s->survived ? "alternativesRemain" : "testedAlternativesRefuted";
    fputs("law def outcomeTable : Path (Prod TrialTotals ReviewState)\n"
          "  (pair (countTrials observedTrials)\n    ", f);
    if (review)
      fprintf(f, "(reviewState (pair (pair %s (pair %s %s)) (map mutationVerdict observedTrials))))",
              r->complete ? "flagYes" : "flagNo", r->bound ? "flagYes" : "flagNo",
              r->control_ok ? "flagYes" : "flagNo");
    else fputs("(assessSet (map mutationVerdict observedTrials)))", f);
    fprintf(f, "\n  (pair expectedTotals %s) := refl\n", state);
  }
  ok = ok && !ferror(f);
  return fclose(f) == 0 && ok;
}

int certify(Session *s) {
  char file[PATH_CAP + 32];
  const char *args[] = {s->checker, "check", "--json", file, NULL};
  Buffer output = {0};
  FILE *stream;
  int fd, ok = 0;
  snprintf(file, sizeof file, "%s/decisions-XXXXXXXX", s->scratch);
  fd = mkstemp(file);
  if (fd < 0) return problem("cannot create private evidence file");
  stream = fdopen(fd, "wb");
  if (!stream) close(fd);
  if (stream && proof_input(s, stream) && read_input(file, SOURCE_CAP, &s->program) &&
      !command(s, args, &output)) {
    JsonFrame frame;
    Json *root = mcp_parse(&frame, output.data, output.len);
    Json *counts = mcp_field(root, "counts");
    Json *ds = mcp_field(root, "diagnostics");
    unsigned proofs, parsed, typed;
    /* Five policy laws, the rows, their aggregate and any reference law. */
    ok = mcp_string(mcp_field(root, "schema"), "repair-check-v1") &&
      literal(mcp_field(root, "ok"), "true") && ds && ds->kind == JSON_ARRAY && !ds->first &&
      unsigned_json(mcp_field(counts, "parsed"), &parsed) &&
      unsigned_json(mcp_field(counts, "typed"), &typed) && parsed == typed &&
      unsigned_json(mcp_field(counts, "laws_discharged"), &proofs) &&
      proofs == 6 + s->schedule.used + (s->opts.rule != GENERAL);
    if (ok) s->policy = digest(s->program);
  }
  unlink(file);
  release(&output);
  return ok || problem("repair-lang refused the mutation evidence");
}
