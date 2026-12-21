/* A staged run is bound to the whole index and its base, including files
   beyond the target. Never use a worktree checkout or run a diff driver. */
#include "workflows/workflow.h"

int index_id(const Session *s, StoreHash *stamp) {
  const char *head[] = {"/usr/bin/git", "-C", s->opts.repo, "rev-parse",
                        "--verify", "--quiet", "HEAD", NULL};
  const char *paths[] = {"/usr/bin/git", "-C", s->opts.repo, "ls-files",
                         "--stage", "-z", "--full-name", NULL};
  Buffer ref = {0}, rows = {0};
  Sha256 hash;
  size_t at = 0;
  int code = command(s, head, &ref), found = 0, ok = 0;
  if (!((code == 0 && (ref.len == 41 || ref.len == 65)) ||
        (code == 1 && !ref.len)) || command(s, paths, &rows) != 0) goto done;
  while (at < rows.len) {
    char *row = rows.data + at;
    const char *end = memchr(row, 0, rows.len - at), *tab;
    if (!end || !(tab = strchr(row, '\t')) || tab - row < 10 ||
        tab[-1] != '0' || tab[-2] != ' ') goto done;
    if (s->opts.file && !strcmp(tab + 1, s->opts.file)) {
      if (found || (strncmp(row, "100644 ", 7) && strncmp(row, "100755 ", 7))) goto done;
      found = 1;
    }
    at = (size_t)(end - rows.data) + 1;
  }
  if (s->opts.file && !found) goto done;
  sha_init(&hash);
  sha_update(&hash, ref.data, ref.len);
  sha_update(&hash, "\0", 1);
  sha_update(&hash, rows.data, rows.len);
  sha_finish(&hash, stamp);
  ok = 1;
done:
  release(&ref);
  release(&rows);
  return ok;
}

static int decimal(const char **pos, unsigned *result) {
  const char *p = *pos;
  unsigned n = 0;
  while (*p >= '0' && *p <= '9') {
    n = 10 * n + (unsigned)(*p++ - '0');
    if (n > SOURCE_CAP + 1) return 0;
  }
  if (p == *pos) return 0;
  *pos = p;
  *result = n;
  return 1;
}
static int ranges(Snapshot *snap, const char *diff) {
  const char *line = diff;
  while (line && *line) {
    const char *next = strchr(line, '\n');
    if (!strncmp(line, "@@ -", 4)) {
      unsigned dummy, first, count = 1;
      const char *p = line + 4;
      if (!decimal(&p, &dummy) || (*p == ',' && (++p, !decimal(&p, &dummy))) ||
          strncmp(p, " +", 2)) return 0;
      p += 2;
      if (!decimal(&p, &first) || (*p == ',' && (++p, !decimal(&p, &count))) ||
          strncmp(p, " @@", 3)) return 0;
      if (count) {
        Interval *r;
        if (!first || snap->count == 2048) return 0;
        r = &snap->edits[snap->count++];
        r->first = first;
        r->last = first + count - 1;
      }
    }
    line = next ? next + 1 : NULL;
  }
  return snap->count != 0;
}
int changed(const Session *s, unsigned line) {
  unsigned i;
  if (!s->opts.repo) return 1;
  for (i = 0; i < s->base.count; ++i) {
    const Interval *r = s->base.edits + i;
    if (r->first <= line && line <= r->last) return 1;
  }
  return 0;
}
int capture(const Session *s, Snapshot *snap) {
  const Options *o = &s->opts;
  Buffer diff = {0};
  if (o->repo) {
    char spec[1030];
    StoreHash after;
    const char *source[] = {"/usr/bin/git", "-C", o->repo, "cat-file", "blob", spec, NULL};
    const char *delta[] = {"/usr/bin/git", "-C", o->repo, "--literal-pathspecs",
      "diff", "--cached", "--no-ext-diff", "--no-textconv", "--no-color",
      "--no-renames", "--inter-hunk-context=0", "--unified=0", "--", o->file, NULL};
    if (!safe_path(o->file)) return problem("use a repository-relative literal path");
    snprintf(spec, sizeof spec, ":%s", o->file);
    if (!index_id(s, &snap->index) || command(s, source, &snap->text) ||
        command(s, delta, &diff) || !ranges(snap, diff.data) ||
        !index_id(s, &after) || !same(snap->index, after)) {
      release(&diff);
      return problem("no stable staged file with added lines, or Git exceeded a bound");
    }
    release(&diff);
  } else if (!(o->project ? read_member(s, o->file, &snap->text) :
               read_input(o->file, SOURCE_CAP, &snap->text)))
    return problem("cannot read a bounded regular source file");
  if (!snap->text.len || snap->text.len > SOURCE_CAP || memchr(snap->text.data, 0, snap->text.len))
    return problem("expected nonempty text up to 256 KiB");
  snap->source = digest(snap->text);
  return 1;
}

int still_current(const Session *s) {
  Snapshot now = {0};
  int ok = capture(s, &now) && same(now.source, s->base.source)
    && (!s->opts.repo || same(now.index, s->base.index));
  release(&now.text);
  return ok || problem("stale snapshot, discard this run");
}
