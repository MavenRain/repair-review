/* Token selection for a deliberately small, explicit source profile.
   A named declaration is required even for an exact byte selection. */
#include "workflows/workflow.h"
#include <errno.h>
#include <inttypes.h>

typedef struct {
  const char *p;
  unsigned size, line, col;
} Token;

static int eq(Token t, const char *s) {
  return strlen(s) == t.size && !memcmp(t.p, s, t.size);
}

static int word(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_' || c >= 128;
}

static const char *quoted(const char *p, char q) {
  ++p;
  while (*p) {
    if (*p == q) return p + 1;
    if (*p == '\\' && p[1]) ++p;
    ++p;
  }
  return NULL;
}
static const char *raw_string(const char *start) {
  const char *p = start + 1, *first = p;
  size_t hashes;
  while (*p == '#') ++p;
  if (*p != '"') return start;
  hashes = (size_t)(p - first);
  while (*++p)
    if (*p == '"' && !strncmp(p + 1, first, hashes)) return p + 1 + hashes;
  return NULL;
}

static int tokenize(const Session *s, Buffer source, Token *tokens, unsigned *used) {
  const char *p = source.data;
  unsigned line = 1, column = 1;
  int rust = s->opts.lang == RUST;
  while (*p) {
    const char *begin = p;
    int emit = 1;
    if (strchr(" \t\r\n", *p)) { ++p; emit = 0; }
    else if ((rust && !strncmp(p, "//", 2)) || (!rust && !strncmp(p, "--", 2))) {
      p += strcspn(p, "\n");
      emit = 0;
    } else if (rust && !strncmp(p, "/*", 2)) {
      unsigned depth = 1;
      p += 2;
      while (depth && *p) {
        if (!strncmp(p, "/*", 2)) { ++depth; p += 2; }
        else if (!strncmp(p, "*/", 2)) { --depth; p += 2; }
        else ++p;
      }
      if (depth) return 0;
      emit = 0;
    } else if (rust && (*p == 'r' || ((*p == 'b' || *p == 'c') && p[1] == 'r'))) {
      const char *prefix = p + (*p != 'r');
      p = raw_string(prefix);
      if (!p) return 0;
      if (p == prefix) {
        if (p[1] == '#') return 0;
        while (word((unsigned char)*p)) ++p;
      }
    } else if (*p == '"' || (rust && *p == '\'')) {
      if (rust && *p == '\'' && word((unsigned char)p[1]) && p[2] != '\'')
        return 0; /* Lifetimes require a wider Rust parser. */
      p = quoted(p, *p);
      if (!p) return 0;
    } else if (word((unsigned char)*p)) {
      do ++p; while (word((unsigned char)*p) || (!rust && *p == '\''));
    } else {
      static const char *const punctuation[] = {
        "<<=", ">>=", "->", "=>", ":=", "::", "<=", ">=", "==", "!=",
        "&&", "||", "+=", "-=", "*=", "/=", "%=", "<<", ">>", "..", NULL
      };
      unsigned i;
      for (i = 0; punctuation[i] && strncmp(p, punctuation[i], strlen(punctuation[i])); ++i) {}
      p += punctuation[i] ? strlen(punctuation[i]) : 1;
    }
    if (emit) {
      Token *t = tokens + (*used)++;
      t->p = begin;
      t->size = (unsigned)(p - begin);
      t->line = line;
      t->col = column;
    }
    while (begin < p) {
      if (*begin++ == '\n') { column = 1; ++line; }
      else ++column;
    }
  }
  return 1;
}

/* Alternatives are exact tokens. Adjacent identifier bytes, comments and
   string contents never become separate sites. */
typedef struct {
  Language lang;
  const char *name;
  const char *tokens[MAX_CHOICES + 1];
} Group;
static const Group groups[] = {
  { REPAIR, "comparison", {"cmpLt", "cmpLe", "cmpGt", "cmpGe", "cmpEq", "cmpNe", NULL} },
  { REPAIR, "predicate", {"natLe", "natEq", NULL} },
  { REPAIR, "boolean", {"flagYes", "flagNo", NULL} },
  { REPAIR, "boundary", {"0", "1", NULL} },
  { ERRAND_GUEST, "comparison", {"intLt", "intLe", "intEq", NULL} },
  { ERRAND_GUEST, "boolean", {"boolAnd", "boolOr", NULL} },
  { ERRAND_GUEST, "boolean", {"true", "false", NULL} },
  { ERRAND_GUEST, "arithmetic", {"intAdd", "intSub", "intMul", NULL} },
  { PAYOFF_GUEST, "comparison", {"ordLt", "ordEq", "ordGt", NULL} },
  { RUST, "comparison", {"<", "<=", ">", ">=", "==", "!=", NULL} },
  { RUST, "boolean", {"&&", "||", NULL} },
  { RUST, "boolean", {"true", "false", NULL} },
  { RUST, "arithmetic", {"+", "-", NULL} },
  { RUST, "arithmetic", {"saturating_sub", "wrapping_sub", "checked_sub", NULL} },
  { RUST, "boundary", {"0", "1", NULL} }
};

/* Only closed decimal tokens are shifted. A number that cannot be
   represented exactly supplies no neighbour in that direction. */
static int guest_atom(Schedule *q, const Options *o, Token t, unsigned offset, unsigned target) {
  Site *site;
  unsigned j;
  int digit = t.p[0] >= '0' && t.p[0] <= '9';
  if (!o->alternatives && !digit) return 1;
  if (t.size >= sizeof q->sites[0].matched || q->sites_used == MAX_SITES)
    return problem("guest atom or site limit exceeded");
  site = q->sites + q->sites_used;
  memcpy(site->matched, t.p, t.size);
  site->matched[t.size] = 0;
  site->offset = offset;
  site->target = target;
  site->line = t.line;
  site->column = t.col;
  site->old = site->matched;
  if (digit) {
    for (j = 0; j < t.size; ++j) if (t.p[j] < '0' || t.p[j] > '9') return 1;
  } else if (!identifier(site->matched)) return 1;
  if (o->alternatives) {
    site->family = "explicit";
    for (j = 0; j < o->alternatives; ++j) {
      const char *atom = o->atoms[j];
      if (!strcmp(atom, site->old)) return problem("replacement must change the selected token");
      site->choices[site->count++] = atom;
    }
  } else {
    char *end;
    uint64_t value;
    errno = 0;
    value = strtoull(site->old, &end, 10);
    if (errno || *end) return problem("invalid numeric site");
    site->family = "boundary";
    if (value > 0) {
      snprintf(site->patch, sizeof site->patch, "%" PRIu64, value - 1);
      site->choices[site->count++] = site->patch;
    }
    if (value < UINT64_MAX) {
      snprintf(site->other, sizeof site->other, "%" PRIu64, value + 1);
      site->choices[site->count++] = site->other;
    }
  }
  ++q->sites_used;
  return 1;
}

static int select_token(Session *s, Token t, unsigned target) {
  Schedule *q = &s->schedule;
  const Options *o = &s->opts;
  unsigned i, j, k;
  unsigned offset = (unsigned)(t.p - s->base.text.data);
  if (!changed(s, t.line)) return 1;
  if (o->mode == REVIEW &&
      (t.line < s->review.span.first || t.line > s->review.span.last)) return 1;
  if (o->points) {
    for (i = 0; i < o->points && o->offsets[i] != offset; ++i) {}
    if (i == o->points) return 1;
  }
  if (o->alternatives || (o->compiler && o->rule == GENERAL && t.p[0] >= '0' && t.p[0] <= '9'))
    return guest_atom(q, o, t, offset, target);
  for (i = 0; i < sizeof groups / sizeof *groups; ++i) {
    const Group *g = groups + i;
    if (g->lang != o->lang) continue;
    if (o->rule != GENERAL && strcmp(g->name, "comparison") && strcmp(g->name, "predicate"))
      continue;
    for (j = 0; g->tokens[j]; ++j) if (eq(t, g->tokens[j])) {
      Site *site;
      if (q->sites_used == MAX_SITES) return problem("over 32 sites, narrow with --at");
      site = &q->sites[q->sites_used++];
      site->offset = offset;
      site->line = t.line;
      site->column = t.col;
      site->target = target;
      site->old = g->tokens[j];
      site->family = g->name;
      for (k = 0; g->tokens[k]; ++k)
        if (j != k) site->choices[site->count++] = g->tokens[k];
      return 1;
    }
  }
  return 1;
}

static int variable(Token t, char *out) {
  if (!t.size || t.size > 64) return 0;
  memcpy(out, t.p, t.size);
  out[t.size] = 0;
  return identifier(out);
}

/* Limit expression replacements to complete, one-line operands. In
   particular, a + b - 1 must never turn into a + b.saturating_sub(1).
   Exact token boundaries protect comments, casts and chained expressions. */
static int expression(Session *s, Token *tokens, unsigned i, unsigned end, unsigned target) {
  const Options *o = &s->opts;
  Schedule *q = &s->schedule;
  Token *t = &tokens[i];
  char a[65], b[65], patch[256];
  unsigned n = end - i, take = 0, j, offset = (unsigned)(t->p - s->base.text.data);
  size_t size;
  Site *site;
  if (!i || (!eq(t[-1], "(") && !eq(t[-1], "{") && !eq(t[-1], "=") &&
             !eq(t[-1], "return") && !eq(t[-1], ","))) return 1;
  if (!changed(s, t->line) || (o->mode == REVIEW &&
      (t->line < s->review.span.first || t->line > s->review.span.last))) return 1;
  if (o->points) {
    for (j = 0; j < o->points && o->offsets[j] != offset; ++j) {}
    if (j == o->points) return 1;
  }
  if (o->rule == ROUND_ZERO && variable(t[0], a)) {
    if (n >= 3 && eq(t[1], "-") && eq(t[2], "1")) {
      take = 3;
      snprintf(patch, sizeof patch, "%s.saturating_sub(1)", a);
    } else if (n >= 6 && eq(t[1], ".") && eq(t[3], "(") && eq(t[4], "1") && eq(t[5], ")") &&
               (eq(t[2], "wrapping_sub") || eq(t[2], "saturating_sub"))) {
      take = 6;
      snprintf(patch, sizeof patch, "%s.%s(1)", a,
               eq(t[2], "saturating_sub") ? "wrapping_sub" : "saturating_sub");
    }
  } else if (o->rule == CHECKED_ADD && n >= 6) {
    if (eq(t[0], "Some") && eq(t[1], "(") && variable(t[2], a)) {
      if (eq(t[3], "+") && variable(t[4], b) && eq(t[5], ")")) take = 6;
      else if (n >= 9 && eq(t[3], ".") && (eq(t[4], "wrapping_add") || eq(t[4], "saturating_add")) &&
               eq(t[5], "(") && variable(t[6], b) && eq(t[7], ")") && eq(t[8], ")")) take = 9;
      if (take) snprintf(patch, sizeof patch, "%s.checked_add(%s)", a, b);
    } else if (variable(t[0], a) && eq(t[1], ".") && eq(t[2], "checked_add") &&
               eq(t[3], "(") && variable(t[4], b) && eq(t[5], ")")) {
      take = 6;
      snprintf(patch, sizeof patch, "Some(%s.wrapping_add(%s))", a, b);
    }
  }
  if (!take || t[take-1].line != t->line ||
      (n > take && !eq(t[take], ")") && !eq(t[take], "}") &&
       !eq(t[take], ";") && !eq(t[take], ","))) return 1;
  size = (size_t)(t[take-1].p + t[take-1].size - t->p);
  if (size >= sizeof q->sites[0].matched || memchr(t->p, '/', size)) return 1;
  if (q->sites_used == MAX_SITES) return problem("too many matching expressions");
  site = q->sites + q->sites_used++;
  site->offset = offset;
  site->target = target;
  site->line = t->line;
  site->column = t->col;
  site->family = rule_name(o->rule);
  memcpy(site->matched, t->p, size);
  site->matched[size] = 0;
  strcpy(site->patch, patch);
  site->old = site->matched;
  site->choices[0] = site->patch;
  site->count = 1;
  return 1;
}

/* The conclusion must itself be a path. A Path argument, a product with
   proof components or an alias for a type is not a named observation. */
static int path_result(const Token *t, unsigned begin, unsigned end) {
  unsigned i, result = begin + 1, depth = 0;
  if (begin >= end || !eq(t[begin], ":")) return 0;
  for (i = result; i < end; ++i) {
    if (eq(t[i], "(")) ++depth;
    else if (eq(t[i], ")")) {
      if (!depth) return 0;
      --depth;
    } else if (!depth && eq(t[i], "->")) result = i + 1;
  }
  return !depth && result < end && (eq(t[result], "Path") || eq(t[result], "PathP"));
}

static int resolve(Session *s, Token *tokens, unsigned used, int target, int claims) {
  unsigned targets[MAX_NAMES] = {0}, laws[MAX_NAMES] = {0};
  unsigned i, j, depth = 0;
  const Options *o = &s->opts;
  int rust = o->lang == RUST;
  for (i = 0; i + 1 < used; ++i) {
    unsigned start, end, a;
    int proof = 0;
    if (!rust && !o->entry && eq(tokens[i], "import"))
      return problem("supply a project root for Errand imports");
    if (eq(tokens[i], "{")) { ++depth; continue; }
    if (eq(tokens[i], "}")) { if (depth) --depth; continue; }
    if (depth || !eq(tokens[i], rust ? "fn" : "def")) continue;
    start = i + 2;
    if (rust) {
      unsigned block = 1;
      if (start >= used || !eq(tokens[start], "(")) continue;
      for (a = i; a && !eq(tokens[a-1], "}") && !eq(tokens[a-1], ";"); --a)
        if (eq(tokens[a-1], "#")) proof = 1;
      while (start < used && !eq(tokens[start], "{") && !eq(tokens[start], ";")) ++start;
      if (start == used || !eq(tokens[start], "{")) continue;
      end = ++start;
      while (end < used && block) {
        if (eq(tokens[end], "{")) ++block;
        if (eq(tokens[end], "}")) --block;
        ++end;
      }
      if (block) return problem("unterminated function body");
      --end;
    } else {
      if (i && eq(tokens[i-1], "law")) proof = 1;
      while (start < used && !eq(tokens[start], ":=")) {
        if (eq(tokens[start], "Path") || eq(tokens[start], "PathP") ||
            eq(tokens[start], "Type")) proof = 1;
        ++start;
      }
      if (start == used) return problem("missing declaration body");
      if (claims && path_result(tokens, i + 2, start))
        for (j = 0; j < o->checks; ++j)
          if (eq(tokens[i+1], o->laws[j])) {
            ++laws[j];
            s->law_lines[j] = tokens[i].line;
          }
      end = ++start;
      while (end < used && !eq(tokens[end], "def") &&
             !(eq(tokens[end], "law") && end + 1 < used && eq(tokens[end+1], "def"))) ++end;
    }
    if (target) for (j = 0; j < o->defs; ++j) if (eq(tokens[i+1], o->names[j])) {
      if (proof) return problem("cannot mutate types, proofs or attributed Rust functions");
      ++targets[j];
      for (a = start; a < end; ++a) {
        if (!rust && (eq(tokens[a], "Path") || eq(tokens[a], "PathP") ||
                      eq(tokens[a], "refl") || eq(tokens[a], "Type")))
          return problem("proofs and type expressions are outside the mutation profile");
        if (rust && (eq(tokens[a], "fn") || eq(tokens[a], "#") ||
            (eq(tokens[a], "!") && a > start && word((unsigned char)tokens[a-1].p[0]))))
          return problem("nested Rust definitions, attributes and macros are outside this profile");
        if (o->rule == ROUND_ZERO || o->rule == CHECKED_ADD) {
          if (!rust || !expression(s, tokens, a, end, j)) return 0;
        } else if (!(rust && a > start && eq(tokens[a-1], ".") &&
                     (eq(tokens[a], "0") || eq(tokens[a], "1"))) &&
                   !select_token(s, tokens[a], j)) return 0;
      }
    }
    i = rust ? end : end - 1;
  }
  if (target) for (j = 0; j < o->defs; ++j)
    if (targets[j] != 1) return problem("each target must be a unique supported definition");
  if (!rust && claims) for (j = 0; j < o->checks; ++j)
    if (laws[j] != 1) return problem("each --law must name a unique Path or PathP declaration");
  return 1;
}

static int add_plan(Schedule *q, Edit first, Edit second) {
  Plan *p;
  if (q->used == MAX_TRIALS) return problem("over 96 plans, narrow the scope with --at");
  p = &q->plans[q->used++];
  p->count = second.site ? 2 : 1;
  p->edits[0] = first;
  p->edits[1] = second;
  return 1;
}
int schedule(Session *s) {
  unsigned used = 0, i, j;
  Schedule *q = &s->schedule;
  Token *t = calloc(s->base.text.len + 1, sizeof *t);
  int separate = s->inputs.entry.data != NULL;
  int ok = t && tokenize(s, s->base.text, t, &used) && resolve(s, t, used, 1, !separate);
  free(t);
  if (ok && separate) {
    used = 0;
    t = calloc(s->inputs.entry.len + 1, sizeof *t);
    ok = t && tokenize(s, s->inputs.entry, t, &used) && resolve(s, t, used, 0, 1);
    free(t);
  }
  if (!ok) return problem("cannot isolate the requested source");
  if (s->opts.diagnostic_line && (s->opts.checks != 1 ||
      s->law_lines[0] != s->opts.diagnostic_line))
    return problem("diagnostic location changed, rerun the native check");
  if (!q->sites_used) return problem("no supported mutation in the selected scope");
  if (s->opts.points && q->sites_used != s->opts.points)
    return problem("stale or unsupported --at byte offset");
  if (s->opts.pair && q->sites_used != 2)
    return problem("--pair needs two eligible sites, select exact offsets with --at");
  for (i = 0; i < s->opts.defs; ++i) {
    for (j = 0; j < q->sites_used && q->sites[j].target != i; ++j) {}
    if (j == q->sites_used) return problem("each --def must contribute a selected site");
  }
  for (i = 0; i < q->sites_used; ++i) {
    Site *site = q->sites + i;
    for (j = 0; j < site->count; ++j) {
      Edit edit = {site, site->choices[j]}, empty = {NULL, NULL};
      if (!add_plan(q, edit, empty)) return 0;
    }
  }
  if (s->opts.pair) {
    Site *a = q->sites, *b = q->sites + 1;
    for (i = 0; i < a->count; ++i) for (j = 0; j < b->count; ++j) {
      Edit first = {a, a->choices[i]}, second = {b, b->choices[j]};
      if (!add_plan(q, first, second)) return 0;
    }
  }
  return q->used > 0;
}
int materialize(const Session *s, const Plan *plan, Buffer *b) {
  Buffer original = s->base.text;
  size_t at = 0, length = original.len;
  unsigned i;
  if (!plan->count || plan->count > 2) return 0;
  for (i = 0; i < plan->count; ++i) {
    const Edit *e = plan->edits + i;
    size_t n = strlen(e->site->old), offset = e->site->offset;
    if (offset < at || offset + n > original.len ||
        memcmp(original.data + offset, e->site->old, n) ||
        !strcmp(e->site->old, e->replacement) || !changed(s, e->site->line)) return 0;
    at = offset + n;
    length = length - n + strlen(e->replacement);
  }
  if (length > SOURCE_CAP || !(b->data = malloc(length + 1))) return 0;
  b->len = 0;
  at = 0;
  for (i = 0; i < plan->count; ++i) {
    const Edit *e = plan->edits + i;
    size_t n = strlen(e->replacement), gap = e->site->offset - at;
    memcpy(b->data + b->len, original.data + at, gap);
    b->len += gap;
    memcpy(b->data + b->len, e->replacement, n);
    b->len += n;
    at = e->site->offset + strlen(e->site->old);
  }
  memcpy(b->data + b->len, original.data + at, original.len - at);
  b->len += original.len - at;
  b->data[b->len] = 0;
  return b->len == length && !same(s->base.source, digest(*b));
}
