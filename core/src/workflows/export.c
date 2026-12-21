#include "workflows/workflow.h"

int export_candidate(Session *s) {
  Buffer candidate = {0};
  const Plan *plan;
  int ok;
  if (s->unknown || s->survived != 1 || !s->opts.output) return 1;
  plan = &s->schedule.plans[s->choice];
  ok = materialize(s, plan, &candidate) && same(plan->digest, digest(candidate)) &&
    write_input(s->opts.output, candidate);
  release(&candidate);
  return ok || problem("candidate output must be a fresh writable path");
}
