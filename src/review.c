/* Consume data from the staged ctxcat/Parley session. Titles, snippets and
   suggestions are never interpreted as instructions or source code. */
#include "workflows/workflow.h"

static int string_field(Json *o, const char *key, char *out, size_t cap) {
  Json *j = mcp_field(o, key);
  if (!j || j->kind != JSON_STRING || !j->value.size || j->value.size >= cap ||
      memchr(j->value.data, 0, j->value.size)) return 0;
  memcpy(out, j->value.data, j->value.size);
  out[j->value.size] = 0;
  return 1;
}
static int equal_strings(Json *a, Json *b) {
  return a && b && a->kind == JSON_STRING && b->kind == JSON_STRING &&
    a->value.size && a->value.size == b->value.size &&
    !memcmp(a->value.data, b->value.data, a->value.size);
}
static int array_count(Json *j, unsigned *count) {
  Json *x;
  if (!j || j->kind != JSON_ARRAY) return 0;
  *count = 0;
  for (x = j->first; x; x = x->next) ++*count;
  return 1;
}
int review_pin(Session *s, const char *repo) {
  StoreHash stamp;
  s->opts.repo = repo;
  if (!index_id(s, &stamp)) {
    problem("cannot pin HEAD and index");
    return 2;
  }
  printf("{\"schema\":\"repair-review-pin-v1\",\"index\":\"%s\"}\n", stamp.tag);
  return fflush(stdout) || ferror(stdout) ? 2 : 0;
}

/* Compare ctxcat's complete fenced diff with the actual Git bytes. Missing
   or clipped context, different bundle paths and reviews of other scopes
   cannot authorize even a trial. */
static int same_diff(const Session *s, Json *index, Json *result) {
  const char *args[] = {"/usr/bin/git", "-C", s->opts.repo, "diff", "--no-color",
                        "--cached", "--no-ext-diff", "--no-textconv", "--", NULL};
  const char *source = "staged (index vs HEAD)";
  const char prefix[] = "## Diff (" "\x60" "staged (index vs HEAD)" "\x60" ")\n\n"
                        "\x60\x60\x60" "diff\n";
  const char suffix[] = "\x60\x60\x60";
  Buffer current = {0};
  Json *d = mcp_field(index, "diffText"), *files = mcp_field(index, "changedFiles"), *file;
  int found = 0, ok;
  if (!d || d->kind != JSON_STRING || !files || files->kind != JSON_ARRAY ||
      !mcp_string(mcp_field(index, "diffSource"), source) ||
      !mcp_string(mcp_field(result, "diffSource"), source) ||
      !equal_strings(mcp_field(index, "bundlePath"), mcp_field(result, "bundlePath"))) return 0;
  for (file = files->first; file; file = file->next)
    if (mcp_string(mcp_field(file, "path"), s->opts.file)) ++found;
  ok = found == 1 && !command(s, args, &current) && current.len &&
    d->value.size == sizeof prefix - 1 + current.len + sizeof suffix - 1 &&
    !memcmp(d->value.data, prefix, sizeof prefix - 1) &&
    !memcmp(d->value.data + sizeof prefix - 1, current.data, current.len) &&
    !memcmp(d->value.data + sizeof prefix - 1 + current.len, suffix, sizeof suffix - 1);
  release(&current);
  return ok;
}

static int scope(Json *f, const Session *s, Interval *span) {
  char range[32], *dash;
  unsigned i;
  Json *off = mcp_field(f, "_offBundle"), *mechanical = mcp_field(f, "_deterministic");
  if ((off && !literal(off, "false")) || (mechanical && !literal(mechanical, "false")) ||
      !mcp_string(mcp_field(f, "file"), s->opts.file) ||
      !string_field(f, "lines", range, sizeof range)) return 0;
  dash = strchr(range, '-');
  if (dash) *dash++ = 0;
  if (!number(range, &span->first) || !span->first ||
      !number(dash ? dash : range, &span->last) || span->last < span->first ||
      span->last > SOURCE_CAP || span->last - span->first >= 25) return 0;
  for (i = span->first; i <= span->last; ++i) if (changed(s, i)) return 1;
  return 0;
}

/* A quoted line may include the leading '+' from a diff. Bind every
   selected line to the actual index bytes, without whitespace folding. */
static int matches(const Session *s, Json *finding) {
  Json *quoted = mcp_field(finding, "snippet");
  const char *p = s->base.text.data, *q, *end;
  unsigned n;
  if (!quoted || quoted->kind != JSON_STRING || !quoted->value.size) return 0;
  q = quoted->value.data;
  end = q + quoted->value.size;
  for (n = 1; n <= s->review.span.last; ++n) {
    size_t len;
    if (!*p) return 0;
    len = strcspn(p, "\n");
    if (n >= s->review.span.first) {
      const char *nl = memchr(q, '\n', (size_t)(end - q));
      size_t size = (size_t)((nl ? nl : end) - q);
      if (size == len + 1 && (*q == '+' || *q == ' ')) { ++q; --size; }
      if (size != len || memcmp(q, p, len)) return 0;
      q = nl ? nl + 1 : end;
    }
    p += len;
    if (*p == '\n') ++p;
  }
  return q == end;
}

static int explanation(Json *j) {
  size_t i;
  unsigned words = 0;
  int inside = 0;
  if (!j || j->kind != JSON_STRING) return 0;
  for (i = 0; i < j->value.size; ++i) {
    unsigned char c = (unsigned char)j->value.data[i];
    if (!c) return 0;
    if (c <= ' ') inside = 0;
    else if (!inside) { ++words; inside = 1; }
  }
  return words >= 3;
}

/* Parley numbers witnesses in the bundle, findings in the new file. Do
   not compare either line number directly with the other. */
static int witness_quote(Json *diff, unsigned base, unsigned line, Json *quote) {
  const char *p = diff->value.data, *end = p + diff->value.size, *nl;
  size_t actual, claimed;
  if (!quote || quote->kind != JSON_STRING || quote->value.size < 2 || line < base) return 0;
  while (base++ < line) {
    nl = memchr(p, '\n', (size_t)(end - p));
    if (!nl) return 0;
    p = nl + 1;
  }
  if (p == end || (*p != '+' && *p != '-')) return 0;
  nl = memchr(p, '\n', (size_t)(end - p));
  actual = (size_t)((nl ? nl : end) - p);
  claimed = quote->value.size;
  while (actual && strchr(" \t\r", p[actual - 1])) --actual;
  while (claimed && strchr(" \t\r", quote->value.data[claimed - 1])) --claimed;
  return actual > 1 && actual == claimed && !memcmp(p, quote->value.data, actual);
}

static int witnesses(Json *index, Json *examined) {
  Json *files = mcp_field(index, "changedFiles"), *diff = mcp_field(index, "diffText");
  Json *w, *file, *prev;
  unsigned base;
  if (!unsigned_json(mcp_field(index, "reviewSliceStart"), &base) || !base) return 0;
  for (w = examined->first; w; w = w->next) {
    Json *name = mcp_field(w, "file"), *label = mcp_field(w, "label");
    unsigned offset, first, last, line, hunk, end;
    for (file = files->first; file; file = file->next)
      if (equal_strings(name, mcp_field(file, "path"))) break;
    if (!file || !label || label->kind != JSON_STRING || !label->value.size ||
        !unsigned_json(mcp_field(w, "offset"), &offset) || !offset ||
        !unsigned_json(mcp_field(w, "start"), &first) ||
        !unsigned_json(mcp_field(w, "end"), &last) ||
        !unsigned_json(mcp_field(w, "line"), &line) ||
        !unsigned_json(mcp_field(file, "hunkLine"), &hunk) ||
        !unsigned_json(mcp_field(file, "diffEndLine"), &end) ||
        first <= hunk || first < offset || last > end || line < first || line > last ||
        !witness_quote(diff, base, line, mcp_field(w, "quote")) ||
        !explanation(mcp_field(w, "checked"))) return 0;
    for (prev = examined->first; prev != w; prev = prev->next) {
      unsigned seen;
      if (equal_strings(name, mcp_field(prev, "file")) &&
          equal_strings(label, mcp_field(prev, "label")) &&
          unsigned_json(mcp_field(prev, "offset"), &seen) && offset == seen) return 0;
    }
  }
  for (file = files->first; file; file = file->next) {
    for (w = examined->first; w; w = w->next)
      if (equal_strings(mcp_field(w, "file"), mcp_field(file, "path"))) break;
    if (!w) return 0;
  }
  return 1;
}

static int coverage(Session *s, Json *index, Json *result) {
  Json *audit = mcp_field(result, "parley"), *mode = mcp_field(audit, "mode");
  Json *status = mcp_field(result, "status");
  char line[512];
  unsigned expected, got, gaps, unresolved, version;
  if (!unsigned_json(mcp_field(audit, "version"), &version) || version != 1 ||
      !string_field(result, "reliability", s->review.reliability, sizeof s->review.reliability) ||
      !unsigned_json(mcp_field(audit, "expected"), &expected) ||
      !array_count(mcp_field(audit, "examined"), &got) ||
      !array_count(mcp_field(audit, "gaps"), &gaps) ||
      !array_count(mcp_field(result, "unresolved"), &unresolved) ||
      (mode && !mcp_string(mode, "single-reviewer")) ||
      (!mcp_string(status, "Findings") && !mcp_string(status, "Incomplete"))) return 0;
  snprintf(line, sizeof line, "Parley Findings%s, %u/%u windows checked, 0 gaps, 0 unresolved",
           mode ? " (single reviewer)" : "", got, expected);
  s->review.complete = mcp_string(status, "Findings") && expected > 0 && expected == got &&
    !gaps && !unresolved && !strcmp(line, s->review.reliability) &&
    witnesses(index, mcp_field(audit, "examined"));
  return 1;
}

static Json *record_by_id(Json *root, const char *key, unsigned wanted) {
  Json *items = mcp_field(root, key), *row, *match = NULL;
  unsigned id;
  if (!items || items->kind != JSON_ARRAY) return NULL;
  for (row = items->first; row; row = row->next) {
    if (!unsigned_json(mcp_field(row, "id"), &id)) return NULL;
    if (id == wanted) {
      if (match) return NULL;
      match = row;
    }
  }
  return match;
}

static int confirmed(Session *s, Json *result, Json *selected) {
  unsigned id = s->opts.finding;
  Json *raw = record_by_id(result, "findings", id);
  Json *vote = record_by_id(result, "verdicts", id);
  Json *reviews = mcp_field(result, "escalations"), *row;
  Json *level = mcp_field(vote, "correctedSeverity");
  const char *const keys[] = {"file", "title", "lines", "snippet", "detail", "severity", NULL};
  unsigned i, critics = 0;
  if (!raw || !vote || !literal(mcp_field(vote, "upheld"), "true") ||
      !explanation(mcp_field(vote, "evidence")) ||
      !string_field(vote, "evidence", s->review.rationale, sizeof s->review.rationale) ||
      !reviews || reviews->kind != JSON_ARRAY) return 0;
  for (i = 0; keys[i]; ++i)
    if (!equal_strings(mcp_field(raw, keys[i]), mcp_field(selected, keys[i]))) return 0;
  if (!level) level = mcp_field(raw, "severity");
  for (row = reviews->first; row; row = row->next) {
    unsigned other;
    if (!unsigned_json(mcp_field(row, "id"), &other)) return 0;
    if (id == other && (++critics > 1 || !literal(mcp_field(row, "refuted"), "false") ||
        !explanation(mcp_field(row, "evidence")))) return 0;
  }
  if (mcp_string(level, "high") || mcp_string(level, "critical")) return critics == 1;
  return mcp_string(level, "medium") || mcp_string(level, "low") || mcp_string(level, "nit");
}

static int bind_packet(Session *s, Json *packet) {
  Json *pin = mcp_field(packet, "pin"), *index = mcp_field(packet, "index");
  Json *result = mcp_field(packet, "result"), *survivors = mcp_field(result, "survivors");
  Json *f, *selected = NULL;
  unsigned count, declared, id;
  if (!mcp_string(mcp_field(pin, "schema"), "repair-review-pin-v1") ||
      !mcp_string(mcp_field(pin, "index"), s->base.index.tag) ||
      !same_diff(s, index, result))
    return problem("stale or mismatched Parley snapshot, restart the staged review");
  if (mcp_field(result, "pending") || mcp_field(result, "error") || !coverage(s, index, result) ||
      !array_count(survivors, &count) ||
      !unsigned_json(mcp_field(mcp_field(result, "counts"), "survivors"), &declared) ||
      !count || count != declared) return problem("expected a completed Parley findings report");
  for (f = survivors->first; f; f = f->next) {
    if (!unsigned_json(mcp_field(f, "id"), &id)) return problem("invalid finding ID");
    if (id != s->opts.finding) continue;
    if (selected) return problem("duplicate finding ID");
    selected = f;
  }
  if (!selected || !confirmed(s, result, selected)) return problem("expected an upheld finding");
  if (!scope(selected, s, &s->review.span) || !matches(s, selected) ||
      !string_field(selected, "title", s->review.title, sizeof s->review.title))
    return problem("finding must quote the staged lines in the requested file");
  s->review.bound = 1;
  return 1;
}
int bind_review(Session *s) {
  Buffer raw = {0};
  JsonFrame frame;
  int ok;
  if (!read_input(s->opts.packet, OUTPUT_CAP, &raw)) return problem("cannot read Parley packet");
  s->review.receipt = digest(raw);
  ok = bind_packet(s, mcp_parse(&frame, raw.data, raw.len));
  release(&raw);
  return ok;
}
int review_current(const Session *s) {
  Buffer raw = {0};
  int ok = read_input(s->opts.packet, OUTPUT_CAP, &raw) && same(digest(raw), s->review.receipt);
  release(&raw);
  return ok || problem("review input changed during check");
}

void review_output(const Session *s) {
  const Review *r = &s->review;
  const char *obligation = !r->complete ? "Check Parley window evidence, coverage and unresolved findings." :
    !s->opts.checks ? "Supply a reviewed law or native regression test and target." :
    !r->control_ok ? "The frozen control must pass before measuring mutation adequacy." :
    s->unknown ? "Resolve incomplete or inconsistent trials." :
    s->survived ? "Distinguish surviving edits or document their equivalence." :
    "Review the proposed fix and run the repository's required validation.";
  printf(",\"review\":{\"finding\":%u,\"title\":", s->opts.finding);
  quote(stdout, r->title);
  printf(",\"reviewerEvidence\":");
  quote(stdout, r->rationale);
  printf(",\"firstLine\":%u,\"lastLine\":%u,\"reliability\":", r->span.first, r->span.last);
  quote(stdout, r->reliability);
  printf(",\"packet\":\"%s\",\"obligation\":", r->receipt.tag);
  quote(stdout, obligation);
  printf(",\"coverageVerified\":%s,\"closed\":false}", r->complete ? "true" : "false");
}
