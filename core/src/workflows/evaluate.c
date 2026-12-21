#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include <unistd.h>
#include "workflows/workflow.h"

static Reading reading(Observation state, const char *reason, const char *law, int code) {
  Reading r = {0};
  r.state = state;
  r.reason = reason;
  r.law = law;
  r.code = code;
  return r;
}

/* The Errand loader prefixes multi-file diagnostics with the originating
   file. A similarly named failure in a dependency cannot kill a mutant. */
static int entry_error(const Session *s, const char *file, Json *message, size_t *skip) {
  char resolved[PATH_CAP];
  const char *paths[2];
  unsigned i;
  if (s->inputs.count < 2) return 1;
  paths[0] = file;
  paths[1] = realpath(file, resolved);
  for (i = 0; i < 2 && paths[i]; ++i) {
    size_t len = strlen(paths[i]);
    if (message->value.size > len && message->value.data[len] == ':' &&
        !memcmp(message->value.data, paths[i], len)) {
      *skip = len + 1;
      return 1;
    }
  }
  return 0;
}

static Reading check_guest(const Session *s, const char *file) {
  const Options *o = &s->opts;
  int errand = o->lang == ERRAND_GUEST;
  const char *schema = errand ? "errand-check-v1" :
                       o->lang == PAYOFF_GUEST ? "payoff-check-v1" : "repair-check-v1";
  const char *const args[] = {o->compiler ? o->compiler : s->checker, "check", "--json", file, NULL};
  Buffer out;
  int code = command(s, args, &out);
  Reading r = reading(OPEN, "checker-error", NULL, code);
  JsonFrame frame;
  Json *report, *ds, *first, *counts;
  unsigned typed, parsed, proofs, i;
  if (code != 0 && code != 1) goto done;
  report = mcp_parse(&frame, out.data, out.len);
  ds = mcp_field(report, "diagnostics");
  counts = mcp_field(report, "counts");
  if (!mcp_string(mcp_field(report, "schema"), schema) ||
      !ds || ds->kind != JSON_ARRAY ||
      !unsigned_json(mcp_field(counts, "parsed"), &parsed) ||
      !unsigned_json(mcp_field(counts, "typed"), &typed) || typed > parsed ||
      !unsigned_json(mcp_field(counts, errand ? "laws" : "laws_discharged"), &proofs) ||
      proofs > typed || (errand && (!mcp_field(report, "entries") ||
                                  mcp_field(report, "entries")->kind != JSON_ARRAY))) goto done;
  first = ds->first;
  if (code == 0 && literal(mcp_field(report, "ok"), "true") && !first &&
      typed == parsed && typed >= o->checks + o->defs && (errand || proofs >= o->checks)) {
    r = reading(PASS, "accepted", NULL, code);
  } else if (code == 1 && literal(mcp_field(report, "ok"), "false") && first &&
             !first->next && typed < parsed) {
    Json *message = mcp_field(first, "message");
    unsigned line;
    size_t skip = 0;
    if (!message || message->kind != JSON_STRING || !message->value.size ||
        memchr(message->value.data, 0, message->value.size)) goto done;
    r.reason = "unrelated-refusal";
    if (mcp_string(mcp_field(first, "code"), "PATH_END") &&
        unsigned_json(mcp_field(first, "line"), &line) && entry_error(s, file, message, &skip))
      for (i = 0; i < o->checks; ++i)
        if (s->law_lines[i] == line && mcp_string(mcp_field(first, "def"), o->laws[i]))
          r = reading(FAIL, "PATH_END", o->laws[i], code);
    if (message->value.size - skip < sizeof r.detail)
      memcpy(r.detail, message->value.data + skip, message->value.size - skip);
  }
done:
  release(&out);
  return r;
}

/* Rust is opt-in, only for trusted, standalone sources and a named libtest
   case. Build errors, filtered runs and process failures are not kills. */
static Reading check_rust(const Session *s, const char *file, unsigned serial) {
  char binary[PATH_CAP + 32], expected[256];
  const char *test = s->opts.laws[0];
  const char *build[] = {s->opts.rustc, "--edition=2021", "--test", "--crate-name",
                         "repair_probe", file, "-o", binary, NULL};
  const char *run[] = {binary, "--exact", test, "--test-threads=1", "--color=never", NULL};
  Buffer out;
  int code;
  Reading r;
  snprintf(binary, sizeof binary, "%s/case%u", s->scratch, serial);
  code = command(s, build, &out);
  release(&out);
  r = reading(OPEN, "rust-build-error", NULL, code);
  if (code == 0) {
    code = command(s, run, &out);
    r = reading(OPEN, "test-incomplete", NULL, code);
    snprintf(expected, sizeof expected, "running 1 test\ntest %s ... %s\n",
             test, code == 0 ? "ok" : "FAILED");
    if (out.data && strstr(out.data, expected)) {
      if (!code && strstr(out.data, "test result: ok. 1 passed; 0 failed; 0 ignored;"))
        r = reading(PASS, "test-passed", test, code);
      if (code == 101 && strstr(out.data, "test result: FAILED. 0 passed; 1 failed; 0 ignored;"))
        r = reading(FAIL, "test-failed", test, code);
    }
    release(&out);
  }
  unlink(binary);
  return r;
}

static Reading execute(const Session *s, Buffer source, unsigned serial) {
  char file[PATH_CAP + 1026], root[PATH_CAP + 1026];
  Reading result;
  int rust = s->opts.lang == RUST;
  if (s->opts.entry) {
    snprintf(file, sizeof file, "%s/%s", s->scratch, s->opts.file);
    snprintf(root, sizeof root, "%s/%s", s->scratch, s->opts.entry);
  } else snprintf(file, sizeof file, "%s/input%u.%s", s->scratch, serial, rust ? "rs" : "lang");
  if (!write_input(file, source)) return reading(OPEN, "write-failed", NULL, -1);
  result = rust ? check_rust(s, file, serial) : check_guest(s, s->opts.entry ? root : file);
  if (unlink(file)) return reading(OPEN, "cleanup-failed", NULL, -1);
  return result;
}

static Observation twice(const Session *s, Buffer source, Row *row, unsigned serial) {
  Reading *a = row->readings, *b = a + 1;
  *a = execute(s, source, serial * 2);
  *b = execute(s, source, serial * 2 + 1);
  if (a->state != b->state) return OPEN;
  if (a->state == FAIL && strcmp(a->law, b->law))
    *b = reading(OPEN, "different-claim", b->law, b->code);
  return b->state;
}

int evaluate(Session *s) {
  unsigned i;
  Observation baseline = twice(s, s->base.text, &s->control, 0);
  if (s->opts.mode == REVIEW) {
    s->review.control_ok = baseline == PASS;
    if (baseline != PASS) {
      s->schedule.used = 0;
      return 1;
    }
  }
  if (s->opts.mode == PROPOSE && baseline != FAIL)
    return problem("proposal search needs the same named failure twice");
  if (s->opts.mode != PROPOSE && baseline != PASS)
    return problem("baseline did not pass twice, check the source, claims and tools");
  for (i = 0; i < s->schedule.used; ++i) {
    Plan *p = &s->schedule.plans[i];
    Row *row = &s->rows[i];
    Buffer candidate = {0};
    Observation outcome;
    if (!materialize(s, p, &candidate)) {
      release(&candidate);
      return problem("could not apply a scoped edit");
    }
    p->digest = digest(candidate);
    outcome = twice(s, candidate, row, i + 1);
    release(&candidate);
    if (outcome == FAIL) { row->verdict = KILLED; ++s->killed; }
    else if (outcome == PASS) { row->verdict = SURVIVED; s->choice = i; ++s->survived; }
    else { row->verdict = UNKNOWN; ++s->unknown; }
  }
  return 1;
}
