/* Freeze the explicit Errand project. The new compiler process receives
   only relative imports in this private tree. */
#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#include "workflows/workflow.h"

int read_member(const Session *s, const char *path, Buffer *data) {
  const char *repo = s->opts.repo;
  if (!safe_path(path)) return 0;
  if (repo) {
    char spec[1030];
    const char *info[] = {"/usr/bin/git", "-C", repo, "--literal-pathspecs",
                          "ls-files", "--stage", "-z", "--", path, NULL};
    const char *source[] = {"/usr/bin/git", "-C", repo, "cat-file", "blob", spec, NULL};
    Buffer row;
    int regular = command(s, info, &row) == 0 && row.len > 10 &&
      (!strncmp(row.data, "100644 ", 7) || !strncmp(row.data, "100755 ", 7)) &&
      strlen(row.data) + 1 == row.len && strchr(row.data, '\t') &&
      !strcmp(strchr(row.data, '\t') + 1, path);
    release(&row);
    snprintf(spec, sizeof spec, ":%s", path);
    return regular && command(s, source, data) == 0;
  } else {
    char file[PATH_CAP], *p;
    struct stat st;
    const char *root = s->opts.project;
    if (!root || strlen(root) + strlen(path) + 2 >= PATH_CAP) return 0;
    snprintf(file, sizeof file, "%s/%s", root, path);
    for (p = file + strlen(root) + 1; *p; ++p) if (*p == '/') {
      *p = 0;
      if (lstat(file, &st) || !S_ISDIR(st.st_mode)) return 0;
      *p = '/';
    }
    return read_input(file, SOURCE_CAP, data);
  }
}

static int relative_to(const char *base, const char *raw, char *out) {
  const char *slash = strrchr(base, '/');
  size_t used = slash ? (size_t)(slash - base) : 0;
  if (!*raw || *raw == '/') return 0;
  memcpy(out, base, used);
  for (;;) {
    size_t len = strcspn(raw, "/");
    if (!len) return 0;
    if (len == 2 && !strncmp(raw, "..", 2)) {
      if (!used) return 0;
      while (used && out[used - 1] != '/') --used;
      if (used) --used;
    } else if (len != 1 || *raw != '.') {
      if (used + len + (used != 0) > 1024) return 0;
      if (used) out[used++] = '/';
      memcpy(out + used, raw, len);
      used += len;
    }
    if (!raw[len]) break;
    raw += len + 1;
  }
  out[used] = 0;
  return safe_path(out);
}

static int parents(const char *root, const char *path, char *file) {
  char *p;
  if (strlen(root) + strlen(path) + 2 >= PATH_CAP) return 0;
  snprintf(file, PATH_CAP, "%s/%s", root, path);
  for (p = file + strlen(root) + 1; *p; ++p) if (*p == '/') {
    struct stat st;
    *p = 0;
    if ((mkdir(file, 0700) && errno != EEXIST) || lstat(file, &st) || !S_ISDIR(st.st_mode)) return 0;
    *p = '/';
  }
  return 1;
}

static const char *trivia(const char *p) {
  for (;;) {
    p += strspn(p, " \t\r\n");
    if (strncmp(p, "--", 2)) return p;
    p += strcspn(p, "\n");
  }
}

static int freeze_file(Session *s, const char *path);

static int follow_imports(Session *s, const char *file, const char *p) {
  for (;;) {
    char raw[1025], path[1025];
    size_t n;
    p = trivia(p);
    if (!*p || (!strncmp(p, "def", 3) && strchr(" \t\r\n", p[3]))) return 1;
    if (strncmp(p, "import", 6)) return 0;
    p = trivia(p + 6);
    if (*p != '"') return 0;
    ++p;
    n = strcspn(p, "\"\\\r\n{");
    if (!n || n > 1024 || p[n] != '"') return 0;
    memcpy(raw, p, n);
    raw[n] = 0;
    if (!relative_to(file, raw, path) || !freeze_file(s, path)) return 0;
    p = trivia(p + n + 1);
    if (*p == '(') {
      ++p;
      for (;;) {
        p = trivia(p);
        if (*p == ')') { ++p; break; }
        if (!*p || *p == '"' || *p == '(') return 0;
        ++p;
      }
    }
  }
}

static int freeze_file(Session *s, const char *path) {
  Inputs *graph = &s->inputs;
  unsigned i;
  char file[PATH_CAP];
  Dependency *node;
  Buffer bytes = {0};
  int ok = 0;
  for (i = 0; i < graph->count; ++i)
    if (!strcmp(path, graph->nodes[i].path)) return !graph->nodes[i].visiting;
  if (graph->count == 64) return 0;
  node = &graph->nodes[graph->count++];
  strcpy(node->path, path);
  node->visiting = 1;
  if (!read_member(s, path, &bytes) || bytes.len > SOURCE_CAP ||
      bytes.len > 1048576u - graph->bytes || memchr(bytes.data, 0, bytes.len) ||
      !parents(s->scratch, path, file)) goto done;
  graph->bytes += (unsigned)bytes.len;
  node->hash = digest(bytes);
  if (!strcmp(path, s->opts.file)) {
    if (!same(node->hash, s->base.source)) goto done;
    graph->selected = 1;
  } else {
    if (!write_input(file, bytes)) goto done;
    node->written = 1;
  }
  if (!follow_imports(s, path, bytes.data)) goto done;
  if (!strcmp(path, s->opts.entry) && strcmp(path, s->opts.file)) {
    graph->entry = bytes;
    bytes.data = NULL;
  }
  node->visiting = 0;
  ok = 1;
done:
  release(&bytes);
  return ok;
}

int freeze_inputs(Session *s) {
  unsigned i;
  Sha256 h;
  if (!s->opts.entry) return 1;
  if (!freeze_file(s, s->opts.entry) || !s->inputs.selected)
    return problem("cannot freeze Errand imports, check the project boundary and reachable target");
  sha_init(&h);
  for (i = 0; i < s->inputs.count; ++i) {
    Dependency *node = s->inputs.nodes + i;
    sha_update(&h, node->path, strlen(node->path) + 1);
    sha_update(&h, node->hash.tag, HASH_CHARS);
  }
  sha_finish(&h, &s->inputs.manifest);
  return 1;
}

int inputs_current(const Session *s) {
  unsigned i;
  for (i = 0; i < s->inputs.count; ++i) {
    const Dependency *node = s->inputs.nodes + i;
    Buffer current = {0};
    int ok = read_member(s, node->path, &current) && same(node->hash, digest(current));
    release(&current);
    if (!ok) return problem("Errand dependency changed during the search");
  }
  return 1;
}

void drop_inputs(Session *s) {
  unsigned i;
  release(&s->inputs.entry);
  for (i = s->inputs.count; i; --i) {
    Dependency *node = &s->inputs.nodes[i-1];
    char file[PATH_CAP + 1026], *p;
    snprintf(file, sizeof file, "%s/%s", s->scratch, node->path);
    if (node->written) unlink(file);
    while ((p = strrchr(file, '/')) && p > file + strlen(s->scratch)) {
      *p = 0;
      rmdir(file);
    }
  }
}
