#include <unistd.h>
#include "workflows/workflow.h"

static int add_name(const char *items[], unsigned *count, const char *arg) {
  unsigned i;
  if (*count == MAX_NAMES || !identifier(arg)) return 0;
  for (i = 0; i < *count; ++i) if (!strcmp(items[i], arg)) return 0;
  items[(*count)++] = arg;
  return 1;
}

int parse_options(Options *o, int argc, char **argv) {
  int i, test = 0, finding = 0;
  unsigned j, k;
  for (i = 1; i < argc; ++i) {
    const char *key = argv[i], *arg;
    if (!strcmp(key, "--pair") && !o->pair) { o->pair = 1; continue; }
    if (++i >= argc || !*argv[i]) return 0;
    arg = argv[i];
    if (!strcmp(key, "--staged") && !o->repo) o->repo = arg;
    else if (!strcmp(key, "--project") && !o->project) o->project = arg;
    else if (!strcmp(key, "--entry") && !o->entry) o->entry = arg;
    else if ((!strcmp(key, "--errand") || !strcmp(key, "--payoff")) && !o->compiler) {
      o->compiler = arg;
      o->lang = !strcmp(key, "--errand") ? ERRAND_GUEST : PAYOFF_GUEST;
    } else if (!strcmp(key, "--with") && o->alternatives < MAX_CHOICES) {
      unsigned value;
      if (!identifier(arg) && !number(arg, &value)) return 0;
      for (j = 0; j < o->alternatives; ++j) if (!strcmp(o->atoms[j], arg)) return 0;
      o->atoms[o->alternatives++] = arg;
    }
    else if (!strcmp(key, "--rule") && o->rule == GENERAL) {
      if (!rule_parse(arg, &o->rule)) return 0;
    }
    else if (o->mode == PROPOSE && !strcmp(key, "--output") && !o->output) o->output = arg;
    else if (!strcmp(key, "--evidence") && !o->evidence) o->evidence = arg;
    else if (o->mode == REVIEW && !strcmp(key, "--parley") && !o->packet) o->packet = arg;
    else if (o->mode == REVIEW && !strcmp(key, "--finding") && !finding) {
      if (!number(arg, &o->finding)) return 0;
      finding = 1;
    }
    else if (!strcmp(key, "--file") && !o->file) o->file = arg;
    else if (!strcmp(key, "--rustc") && !o->rustc) o->rustc = arg;
    else if (!strcmp(key, "--def")) {
      if (!add_name(o->names, &o->defs, arg)) return 0;
    } else if (!strcmp(key, "--law") && !test) {
      if (!add_name(o->laws, &o->checks, arg)) return 0;
    } else if (!strcmp(key, "--test") && !o->checks) {
      if (!add_name(o->laws, &o->checks, arg)) return 0;
      test = 1;
    } else if (!strcmp(key, "--at") && o->points < MAX_SITES) {
      unsigned offset;
      if (!number(arg, &offset)) return 0;
      for (j = 0; j < o->points; ++j) if (offset == o->offsets[j]) return 0;
      o->offsets[o->points++] = offset;
    } else return 0;
  }
  if (!o->file || !!o->rustc != test) return 0;
  if (o->evidence && o->output && !strcmp(o->evidence, o->output)) return 0;
  if (o->compiler && (test || *o->compiler != '/' || access(o->compiler, X_OK))) return 0;
  if (o->project && o->repo) return 0;
  if ((o->project || o->entry) && o->lang != ERRAND_GUEST) return 0;
  if (o->entry && !o->project && !o->repo) return 0;
  if (o->lang == ERRAND_GUEST && (o->project || o->repo)) {
    if (!o->entry) o->entry = o->file;
    if (!safe_path(o->file) || !safe_path(o->entry)) return 0;
  }
  if (o->alternatives && (test || o->points != 1 || o->pair || o->rule != GENERAL)) return 0;
  if ((o->rule == CHECKED_ADD || o->rule == ROUND_ZERO) && !test) return 0;
  if (o->rule == SYMMETRIC_LIMIT || o->rule == INCLUSIVE_RANGE) o->pair = 1;
  if (o->mode == REVIEW) {
    if (!o->repo || !o->packet || !finding) return 0;
    if (!o->defs && !o->checks && !o->points && !o->pair) return 1;
  }
  if (!o->defs || !o->checks) return 0;
  for (j = 0; j < o->defs; ++j) for (k = 0; k < o->checks; ++k)
    if (!strcmp(o->names[j], o->laws[k])) return 0;
  if (test) {
    if (*o->rustc != '/' || access(o->rustc, X_OK)) return 0;
    o->lang = RUST;
  }
  return 1;
}

const char *language_name(Language l) {
  switch (l) {
    case RUST: return "rust";
    case REPAIR: return "repair";
    case ERRAND_GUEST: return "errand";
    case PAYOFF_GUEST: return "payoff";
  }
  return "";
}
void print_reading(Reading r) {
  printf("{\"result\":\"%s\",\"exit\":%d,\"claim\":", r.reason, r.code);
  if (r.law) quote(stdout, r.law);
  else printf("null");
  if (r.detail[0]) { printf(",\"diagnostic\":"); quote(stdout, r.detail); }
  putchar('}');
}
static void print_edits(const Options *o, const Plan *p) {
  unsigned i;
  putchar('[');
  for (i = 0; i < p->count; ++i) {
    const Site *x = p->edits[i].site;
    if (i) putchar(',');
    printf("{\"definition\":\"%s\",\"site\":%u,\"line\":%u,\"column\":%u,\"family\":\"%s\",\"from\":",
           o->names[x->target], x->offset, x->line, x->column, x->family);
    quote(stdout, x->old);
    printf(",\"to\":");
    quote(stdout, p->edits[i].replacement);
    putchar('}');
  }
  putchar(']');
}
static void print_runs(const Row *row) {
  putchar('[');
  print_reading(row->readings[0]);
  putchar(',');
  print_reading(row->readings[1]);
  putchar(']');
}
static int report(Session *s, const ReviewOps *review) {
  unsigned i;
  int reviewing = s->opts.mode == REVIEW;
  int proposing = s->opts.mode == PROPOSE;
  int open = s->unknown || !s->schedule.used || (reviewing && !s->review.control_ok);
  int unique = !open && s->survived == 1;
  printf("{\"schema\":\"%s\",\"language\":\"%s\",\"file\":",
         proposing ? "repair-proposal-v1" : reviewing ? "repair-review-v1" : "repair-mutation-v1",
         s->opts.defs ? language_name(s->opts.lang) : "unassigned");
  quote(stdout, s->opts.file);
  printf(",\"rule\":\"%s\"", rule_name(s->opts.rule));
  if (s->opts.rule != GENERAL)
    printf(",\"ruleSource\":\"%s\"", digest(rule_source(s->opts.rule)).tag);
  if (s->opts.entry) {
    printf(",\"entry\":");
    quote(stdout, s->opts.entry);
    printf(",\"files\":%u,\"manifest\":\"%s\"", s->inputs.count, s->inputs.manifest.tag);
  }
  printf(",\"source\":\"%s\",\"index\":", s->base.source.tag);
  if (s->opts.repo) quote(stdout, s->base.index.tag);
  else printf("null");
  if (reviewing) review->write(s);
  printf(",\"evidence\":\"%s\",\"control\":", s->policy.tag);
  if (s->control.readings[0].reason) print_runs(&s->control);
  else printf("null");
  printf(",\"claims\":[");
  for (i = 0; i < s->opts.checks; ++i) {
    if (i) putchar(',');
    quote(stdout, s->opts.laws[i]);
  }
  putchar(']');
  if (proposing) {
    printf(",\"status\":\"%s\",\"selected\":", open ? "incomplete" :
           unique ? "unique" : s->survived ? "ambiguous" : "no-match");
    if (unique) quote(stdout, s->schedule.plans[s->choice].digest.tag);
    else printf("null");
    printf(",\"counts\":{\"sites\":%u,\"attempted\":%u,"
           "\"refuted\":%u,\"passing\":%u,\"unresolved\":%u},\"candidates\":[",
           s->schedule.sites_used, s->schedule.used, s->killed, s->survived, s->unknown);
  } else {
    printf(",\"status\":\"%s\",\"counts\":{\"sites\":%u,\"attempted\":%u,"
           "\"killed\":%u,\"survived\":%u,\"unresolved\":%u},\"mutants\":[",
           open ? "incomplete" : s->survived ? "survivors" : "all-killed",
           s->schedule.sites_used, s->schedule.used, s->killed, s->survived, s->unknown);
  }
  for (i = 0; i < s->schedule.used; ++i) {
    const Plan *p = s->schedule.plans + i;
    const Row *r = s->rows + i;
    if (i) putchar(',');
    printf("{\"candidate\":\"%s\",\"verdict\":\"%s\",\"edits\":", p->digest.tag,
           r->verdict == KILLED ? (proposing ? "refuted" : "killed") :
           r->verdict == SURVIVED ? (proposing ? "passing" : "survived") : "unresolved");
    print_edits(&s->opts, p);
    printf(",\"runs\":");
    print_runs(r);
    putchar('}');
  }
  puts("]}");
  if (fflush(stdout) || ferror(stdout) || open) return 2;
  if (proposing) return unique ? 0 : 1;
  return s->survived ? 1 : 0;
}

int run_workflow(Session *s, const char *program, const ReviewOps *review) {
  int status = 2;
  if ((s->opts.mode == REVIEW) != (review != NULL)) return 2;
  if (!setup(s, program)) {
    problem("run by path beside repair-runner and langc"); return 2;
  }
  if (!capture(s, &s->base) || !freeze_inputs(s)) goto done;
  if (review && !review->bind(s)) goto done;
  if (s->opts.mode != REVIEW || (s->review.complete && s->opts.checks)) {
    if (!schedule(s) || !evaluate(s)) goto done;
  }
  if (!certify(s) || !inputs_current(s) || !still_current(s) ||
      (review && !review->current(s))) goto done;
  if (s->opts.evidence && !write_input(s->opts.evidence, s->program)) {
    problem("evidence needs a fresh writable path");
    goto done;
  }
  if (s->opts.mode != PROPOSE || export_candidate(s)) status = report(s, review);
done:
  release(&s->program);
  drop_inputs(s);
  release(&s->base.text);
  return status;
}
