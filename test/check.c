#include "test.h"

enum Variant { CONFIRMED, GAPS, OVERTURNED, WRONG_LINE, STALE, HIGH_UNREVIEWED,
               WRONG_WITNESS, MISSING_WITNESS };

static int parley_packet(const char *path, const char *stamp, const char *diff, enum Variant v) {
  char finding[512], fenced[8192];
  FILE *out = fopen(path, "w");
  if (!out) return 0;
  snprintf(fenced, sizeof fenced,
           "## Diff (\x60staged (index vs HEAD)\x60)\n\n\x60\x60\x60" "diff\n%s\x60\x60\x60", diff);
  snprintf(finding, sizeof finding,
           "{\"id\":0,\"title\":\"Gate\",\"detail\":\"Check the guard\","
           "\"file\":\"gate.lang\",\"lines\":\"%s\",\"severity\":\"%s\","
           "\"snippet\":\"+def leftGate : CmpOp := cmpLe\"}",
           v == WRONG_LINE ? "3" : "2", v == HIGH_UNREVIEWED ? "high" : "medium");
  fprintf(out, "{\"pin\":{\"schema\":\"repair-review-pin-v1\",\"index\":\"%s\"},"
          "\"index\":{\"bundlePath\":\"/fixture\",\"diffSource\":\"staged (index vs HEAD)\","
          "\"reviewSliceStart\":22,\"changedFiles\":[{\"path\":\"gate.lang\","
          "\"diffLine\":25,\"hunkLine\":30,\"diffEndLine\":37}],\"diffText\":", v == STALE ? "old" : stamp);
  quote(out, fenced);
  fprintf(out, "},\"result\":{\"bundlePath\":\"/fixture\",\"diffSource\":\"staged (index vs HEAD)\","
          "\"status\":\"%s\",\"reliability\":\"Parley %s (single reviewer), 1/1 windows checked, "
          "%s, 0 unresolved\",\"parley\":{\"version\":1,\"expected\":1,"
          "\"mode\":\"single-reviewer\",\"examined\":[{\"file\":\"gate.lang\","
          "\"offset\":25,\"start\":31,\"end\":37,\"line\":%u,\"label\":\"find:correctness\","
          "\"quote\":\"+def leftGate : CmpOp := cmpLe\",\"checked\":\"%s\"}],\"gaps\":[%s]},"
          "\"counts\":{\"survivors\":1},\"unresolved\":[],\"escalations\":[],"
          "\"findings\":[%s],\"survivors\":[%s],"
          "\"verdicts\":[{\"id\":0,\"upheld\":%s,\"evidence\":\"Check both gate decisions\"}]}}\n",
          v == GAPS ? "Incomplete" : "Findings", v == GAPS ? "Incomplete" : "Findings",
          v == GAPS ? "1 gap" : "0 gaps", v == WRONG_WITNESS ? 31 : 32,
          v == MISSING_WITNESS ? "" : "Checked both admission gates", v == GAPS ? "{}" : "",
          finding, finding, v == OVERTURNED ? "false" : "true");
  return !fclose(out);
}

static int review_cases(const char *directory) {
  char program[PATH_CAP + 32], packet[PATH_CAP], stamp[HASH_CHARS + 1];
  const char *pin[] = {program, "pin", "--staged", directory, NULL};
  const char *git[] = {"/usr/bin/git", "-C", directory, "diff", "--no-color", "--cached", NULL};
  const char *check[] = {program, "--staged", directory, "--file", "gate.lang",
    "--parley", packet, "--finding", "0", "--def", "leftGate", "--law", "requiredGates", NULL};
  Buffer diff;
  Json *index, *j, *review;
  unsigned k;
  int ready;
  snprintf(program, sizeof program, "%s/repair-review", root);
  snprintf(packet, sizeof packet, "%s/review.json", directory);
  index = mcp_field(call(pin, 0), "index");
  if (!index || index->value.size != HASH_CHARS) return 0;
  memcpy(stamp, index->value.data, HASH_CHARS);
  stamp[HASH_CHARS] = 0;
  if (command(&host, git, &diff)) return 0;
  for (k = CONFIRMED; k <= MISSING_WITNESS; ++k) {
    if (!parley_packet(packet, stamp, diff.data, (enum Variant)k)) return 0;
    j = call(check, k == CONFIRMED ? 0 : 2);
    review = mcp_field(j, "review");
    if (k == CONFIRMED) {
      if (!mcp_string(mcp_field(j, "schema"), "repair-review-v1") ||
          !literal(mcp_field(review, "closed"), "false") || !count(j, "killed", 5)) return 0;
      check[9] = NULL;
      if (!mcp_string(mcp_field(call(check, 2), "status"), "incomplete")) return 0;
      check[9] = "--def";
    } else if (k == GAPS || k == WRONG_WITNESS || k == MISSING_WITNESS) {
      if (!mcp_string(mcp_field(j, "status"), "incomplete") || !count(j, "attempted", 0)) return 0;
    } else if (j) return 0;
  }
  ready = parley_packet(packet, stamp, diff.data, CONFIRMED);
  release(&diff);
  return ready && uses_tmpdir(check, 0);
}

/* Keep the temporary repository beneath build. Its index has a valid law.
   The worktree is deliberately unusable throughout the actual check. */
static int staged_case(void) {
  char directory[] = "build/wf-index-XXXXXXXX", input[256];
  const char *init[] = {"/usr/bin/git", "init", "-q", "--template=", directory, NULL};
  const char *add[] = {"/usr/bin/git", "-c", "core.hooksPath=/dev/null", "-C",
                       directory, "add", "--", "gate.lang", NULL};
  Buffer source = {0}, invalid = {"invalid\n", 8}, after = {0};
  int ok;
  if (!mkdtemp(directory) || !fixture_command(init)) return 0;
  snprintf(input, sizeof input, "%s/gate.lang", directory);
  ok = read_input("test/workflows/guards.lang", SOURCE_CAP, &source)
    && write_input(input, source) && fixture_command(add) && !unlink(input)
    && write_input(input, invalid) && review_cases(directory)
    && read_input(input, SOURCE_CAP, &after) && same(digest(after), digest(invalid));
  release(&source);
  release(&after);
  return ok;
}

int main(int argc, char **argv) {
  if (argc != 1 || !start(argv[0], "repair-review")) return 2;
  return finish(staged_case(), "Parley companion");
}
