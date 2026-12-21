/* Exercise the published binaries on private copies. The runner never
   modifies the calling checkout's Git index or invokes an external service. */
#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include <unistd.h>
#include <sys/stat.h>
#include "workflows/workflow.h"

static Session host;
static char root[PATH_CAP], bin[PATH_CAP + 32];
static Buffer response;
static JsonFrame frame;

static int start(const char *path, const char *name) {
  char *slash;
  if (!setup(&host, path) || !realpath(path, root) || !(slash = strrchr(root, '/'))) return 0;
  *slash = 0;
  snprintf(bin, sizeof bin, "%s/%s", root, name);
  return !access(bin, X_OK);
}

static int finish(int success, const char *name) {
  release(&response);
  fprintf(success ? stdout : stderr, "%s checks %s\n", name, success ? "passed" : "failed");
  return success ? 0 : 1;
}

static int fixture_command(const char *const args[]) {
  Buffer out;
  int code = command(&host, args, &out);
  release(&out);
  return code == 0;
}

static Json *call(const char *const args[], int want) {
  int code;
  Json *j;
  release(&response);
  code = command(&host, args, &response);
  if (code != want) {
    fprintf(stderr, "%s expected exit %d, got %d\n", args[0], want, code);
    exit(1);
  }
  if (!response.len && code == 2) return NULL;
  j = mcp_parse(&frame, response.data, response.len);
  if (!j) { fprintf(stderr, "invalid report from %s\n", args[0]); exit(1); }
  return j;
}
static int count(Json *root, const char *name, unsigned want) {
  unsigned n;
  return unsigned_json(mcp_field(mcp_field(root, "counts"), name), &n) && n == want;
}
