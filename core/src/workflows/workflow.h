/* Shared bounds and data crossing the source, process and proof boundaries. */
#ifndef REPAIR_WORKFLOW_H
#define REPAIR_WORKFLOW_H
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "mcp.h"
#include "store/hash.h"

enum { SOURCE_CAP = 262144, OUTPUT_CAP = 2097152, PATH_CAP = 4096,
       MAX_SITES = 32, MAX_TRIALS = 96, MAX_NAMES = 16, MAX_CHOICES = 6 };
typedef enum { REPAIR, RUST, ERRAND_GUEST, PAYOFF_GUEST } Language;
typedef enum { MUTATE, REVIEW, PROPOSE } Mode;
typedef enum { GENERAL, ROUND_ZERO, SYMMETRIC_LIMIT, INCLUSIVE_RANGE, CHECKED_ADD } Rule;
typedef enum { OPEN, PASS, FAIL } Observation;
typedef enum { UNKNOWN, KILLED, SURVIVED } Verdict;
typedef struct { char *data; size_t len; } Buffer;
typedef struct { unsigned first, last; } Interval;
typedef struct {
  const char *file, *repo, *compiler, *rustc;
  const char *project, *entry;
  Mode mode;
  Rule rule;
  const char *output, *evidence;
  const char *packet;
  unsigned finding;
  unsigned diagnostic_line;
  const char *names[MAX_NAMES], *laws[MAX_NAMES];
  const char *atoms[MAX_CHOICES];
  unsigned alternatives;
  unsigned defs, checks, offsets[MAX_SITES], points;
  int pair;
  Language lang;
} Options;
typedef struct {
  Interval span;
  StoreHash receipt;
  char title[1024], reliability[512];
  char rationale[4096];
  int complete, bound, control_ok;
} Review;
typedef struct {
  Buffer text;
  StoreHash source, index;
  Interval edits[2048];
  unsigned count;
} Snapshot;
typedef struct {
  char path[1025];
  StoreHash hash;
  int visiting, written;
} Dependency;
typedef struct {
  Dependency nodes[64];
  unsigned count, bytes, selected;
  StoreHash manifest;
  Buffer entry;
} Inputs;
typedef struct {
  unsigned offset, line, column, target;
  const char *family, *old, *choices[MAX_CHOICES];
  char matched[256], patch[256], other[32];
  unsigned count;
} Site;
typedef struct {
  const Site *site;
  const char *replacement;
} Edit;
typedef struct {
  Edit edits[2];
  unsigned count;
  StoreHash digest;
} Plan;
typedef struct {
  Site sites[MAX_SITES];
  Plan plans[MAX_TRIALS];
  unsigned sites_used, used;
} Schedule;
typedef struct {
  Observation state;
  const char *reason;
  const char *law;
  int code;
  char detail[1024];
} Reading;
typedef struct {
  Reading readings[2];
  Verdict verdict;
} Row;
typedef struct {
  Options opts;
  Review review;
  Snapshot base;
  Inputs inputs;
  Schedule schedule;
  unsigned law_lines[MAX_NAMES];
  Row control, rows[MAX_TRIALS];
  unsigned killed, survived, unknown;
  unsigned choice;
  StoreHash policy;
  Buffer program;
  char runner[PATH_CAP], checker[PATH_CAP], scratch[PATH_CAP];
} Session;

typedef struct {
  int (*bind)(Session *);
  int (*current)(const Session *);
  void (*write)(const Session *);
} ReviewOps;
typedef struct {
  Rule id;
  const char *name, *claim, *scope;
  const unsigned char *source;
  const size_t *length;
} Template;

int parse_options(Options *o, int argc, char **argv);
int run_workflow(Session *s, const char *program, const ReviewOps *review);
const Template *rule_at(Rule rule);
const Template *template_at(unsigned i);

int problem(const char *message);
void quote(FILE *out, const char *s);
int identifier(const char *s);
int safe_path(const char *s);
int number(const char *s, unsigned *n);
int read_input(const char *name, size_t cap, Buffer *b);
int write_input(const char *name, Buffer input);
void release(Buffer *b);
StoreHash digest(Buffer b);
int same(StoreHash a, StoreHash b);
int command(const Session *s, const char *const args[], Buffer *out);
int setup(Session *s, const char *argv0);
void cleanup(void);
int capture(const Session *s, Snapshot *snap);
int index_id(const Session *s, StoreHash *stamp);
int review_pin(Session *s, const char *repo);
int bind_review(Session *s);
void review_output(const Session *s);
int review_current(const Session *s);
int still_current(const Session *s);
int changed(const Session *s, unsigned line);
int read_member(const Session *s, const char *path, Buffer *data);
int freeze_inputs(Session *s);
int inputs_current(const Session *s);
void drop_inputs(Session *s);
int schedule(Session *s);
int materialize(const Session *s, const Plan *plan, Buffer *b);
int evaluate(Session *s);
int certify(Session *s);
int rule_parse(const char *name, Rule *rule);
const char *rule_name(Rule rule);
Buffer rule_source(Rule rule);
int export_candidate(Session *s);
const char *language_name(Language l);
void print_reading(Reading r);
int literal(const Json *j, const char *word);
int unsigned_json(const Json *j, unsigned *n);
#endif
