/* The same source bytes are checked at build time and exposed for reuse.
   Ordinary imports are unnecessary. Each unit checks by itself. */
#include "workflows/workflow.h"
#define domain_source parent_source
#define domain_source_len parent_len
#include "wf-rule-round-zero.inc"
#undef domain_source
#undef domain_source_len
#define domain_source batch_source
#define domain_source_len batch_len
#include "wf-rule-symmetric-limit.inc"
#undef domain_source
#undef domain_source_len
#define domain_source range_source
#define domain_source_len range_len
#include "wf-rule-inclusive-range.inc"
#undef domain_source
#undef domain_source_len
#define domain_source sum_source
#define domain_source_len sum_len
#include "wf-rule-checked-add.inc"
#undef domain_source
#undef domain_source_len

static const Template rules[] = {
  {ROUND_ZERO, "round-zero", "parentBoundary",
   "Rust unsigned predecessor, floor at zero", parent_source, &parent_len},
  {SYMMETRIC_LIMIT, "symmetric-limit", "batchBoundaries",
   "Two admission comparisons around one shared limit", batch_source, &batch_len},
  {INCLUSIVE_RANGE, "inclusive-range", "visitBoundary",
   "Entry and continuation comparisons for a positive inclusive range", range_source, &range_len},
  {CHECKED_ADD, "checked-add", "sumBoundary",
   "Rust optional sum, preserve overflow as None", sum_source, &sum_len}
};

const Template *template_at(unsigned i) {
  return i < sizeof rules / sizeof *rules ? rules + i : NULL;
}
const Template *rule_at(Rule rule) {
  unsigned i;
  for (i = 0; i < sizeof rules / sizeof *rules; ++i)
    if (rules[i].id == rule) return &rules[i];
  return NULL;
}
const char *rule_name(Rule rule) {
  const Template *t = rule_at(rule);
  return t ? t->name : "general";
}
/* Borrowed static source. It has already passed the build-time check. */
Buffer rule_source(Rule rule) {
  const Template *t = rule_at(rule);
  Buffer text = {0};
  if (t) {
    text.data = (char *)t->source;
    text.len = *t->length;
  }
  return text;
}
int rule_parse(const char *name, Rule *rule) {
  unsigned i;
  for (i = 0; i < sizeof rules / sizeof *rules; ++i) if (!strcmp(name, rules[i].name)) {
    *rule = rules[i].id;
    return 1;
  }
  return 0;
}
