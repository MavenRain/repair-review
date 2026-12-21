#include "workflows/workflow.h"

static int usage(int code) {
  fputs("Usage: repair-review pin --staged REPO\n"
        "       repair-review --staged REPO --file FILE --parley PACKET --finding ID\n"
        "       [--def NAME ... (--law NAME ... | --rustc COMPILER --test NAME)]\n"
        "       [--errand COMPILER | --payoff COMPILER] [--entry FILE]\n"
        "       [--at BYTE ...] [--pair] [--rule RULE] [--evidence NEW]\n"
        "Omit targets and checks to record an open obligation. Use trusted Rust fixtures only.\n"
        "Exit 0 for all killed, 1 for survivors, 2 for incomplete or invalid input.\n"
        "The finding remains open under every result.\n", code ? stderr : stdout);
  return code;
}

int main(int argc, char **argv) {
  static Session session;
  static const ReviewOps review = {bind_review, review_current, review_output};
  if (argc == 2 && !strcmp(argv[1], "--help")) return usage(0);
  session.opts.mode = REVIEW;
  if (argc == 4 && !strcmp(argv[1], "pin") && !strcmp(argv[2], "--staged")) {
    if (!setup(&session, argv[0])) return 2;
    return review_pin(&session, argv[3]);
  }
  if (!parse_options(&session.opts, argc, argv)) return usage(2);
  return run_workflow(&session, argv[0], &review);
}
