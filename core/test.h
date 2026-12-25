/* Exercise the published binaries on private copies. The runner never
   modifies the calling checkout's Git index or invokes an external service. */
#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include <unistd.h>
#include <sys/stat.h>
#include <sys/time.h>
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

/* Run a command with TMPDIR set to folder and tell whether it made an entry
   there. An entry changes the modification time, so age the folder first. */
static int enters(const char *folder, const char *const args[], int want) {
  const struct timeval old[2] = {{1, 0}, {1, 0}};
  struct stat st;
  if (utimes(folder, old) || setenv("TMPDIR", folder, 1)) return -1;
  call(args, want);
  return stat(folder, &st) ? -1 : st.st_mtime != 1;
}

/* A command makes its work folder in TMPDIR and removes it at the end. It
   leaves alone a TMPDIR too long for the files inside, and uses /tmp. If a
   sandbox refuses /tmp, the command cannot start, which is exit 2.
   Call this last, because TMPDIR then names a folder that is gone. */
static int uses_tmpdir(const char *const args[], int want) {
  char folder[PATH_CAP + 32], probe[] = "/tmp/wf-tmpdir-XXXXXXXX";
  size_t top, n;
  int good;
  snprintf(folder, sizeof folder, "%s/wf-tmpdir-XXXXXXXX", root);
  if (!mkdtemp(folder)) return 0;
  good = enters(folder, args, want) == 1;
  if (!good) fprintf(stderr, "%s ignored TMPDIR\n", args[0]);
  top = strlen(folder);
  for (n = top; n <= 600; n = strlen(folder)) {
    snprintf(folder + n, sizeof folder - n, "/%0200d", 0);
    if (mkdir(folder, 0700)) return 0;
  }
  if (enters(folder, args, mkdtemp(probe) && !rmdir(probe) ? want : 2)) {
    fprintf(stderr, "%s used a TMPDIR of %u bytes\n", args[0], (unsigned)n);
    good = 0;
  }
  for (; strlen(folder) > top; *strrchr(folder, '/') = 0) rmdir(folder);
  return !rmdir(folder) && good;
}
