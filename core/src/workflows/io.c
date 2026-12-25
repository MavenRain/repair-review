/* No shell or executable command strings. The Errand worker enforces the
   time and stream limits before the parent reads a result. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "workflows/workflow.h"

static char directory[PATH_CAP];

int problem(const char *message) {
  fprintf(stderr, "repair workflow: %s\n", message);
  return 0;
}
void quote(FILE *f, const char *s) {
  const unsigned char *p = (const unsigned char *)s;
  fputc('"', f);
  for (; *p; ++p) {
    if (*p < 32) fprintf(f, "\\u%04x", (unsigned)*p);
    else {
      if (*p == '"' || *p == '\\') fputc('\\', f);
      fputc(*p, f);
    }
  }
  fputc('"', f);
}

int number(const char *p, unsigned *n) {
  unsigned x = 0;
  if (!p || !*p) return 0;
  do {
    unsigned d = (unsigned char)*p - (unsigned)'0';
    if (d > 9 || x > (UINT_MAX - d) / 10) return 0;
    x = x * 10 + d;
  } while (*++p);
  *n = x;
  return 1;
}
int literal(const Json *j, const char *word) {
  return j && j->kind == JSON_LITERAL && j->value.size == strlen(word)
    && !memcmp(j->value.data, word, j->value.size);
}
int unsigned_json(const Json *j, unsigned *n) {
  char value[16];
  if (!j || j->kind != JSON_INTEGER || j->value.size >= sizeof value) return 0;
  memcpy(value, j->value.data, j->value.size);
  value[j->value.size] = 0;
  return number(value, n);
}
static int initial(char c) {
  return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
int identifier(const char *s) {
  if (!s || !initial(*s) || strlen(s) > 100) return 0;
  while (*++s) if (!initial(*s) && (*s < '0' || *s > '9')) return 0;
  return 1;
}
int safe_path(const char *s) {
  if (!s || !*s || *s == '-' || *s == '/' || strlen(s) > 1024) return 0;
  for (;;) {
    size_t n = strcspn(s, "/"), i;
    if (!n || (s[0] == '.' && (n == 1 || (n == 2 && s[1] == '.')))) return 0;
    for (i = 0; i < n; ++i)
      if (!initial(s[i]) && !strchr("0123456789.- ", s[i])) return 0;
    if (!s[n]) return 1;
    s += n + 1;
  }
}

void release(Buffer *b) {
  free(b->data);
  b->data = NULL;
  b->len = 0;
}
StoreHash digest(Buffer b) {
  Sha256 h;
  StoreHash hash;
  sha_init(&h);
  sha_update(&h, b.data, b.len);
  sha_finish(&h, &hash);
  return hash;
}
int same(StoreHash a, StoreHash b) { return !strcmp(a.tag, b.tag); }

static int consume(int fd, size_t cap, Buffer *b) {
  b->data = malloc(cap + 1);
  b->len = 0;
  if (!b->data) return 0;
  while (b->len <= cap) {
    ssize_t n = read(fd, b->data + b->len, cap + 1 - b->len);
    if (n < 0 && errno == EINTR) continue;
    if (n < 0) break;
    if (!n) { b->data[b->len] = 0; return 1; }
    b->len += (size_t)n;
  }
  release(b);
  return 0;
}
int read_input(const char *name, size_t cap, Buffer *b) {
  struct stat st;
  int ok, fd = open(name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
  if (fd < 0) return 0;
  ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && consume(fd, cap, b);
  close(fd);
  return ok;
}
int write_input(const char *name, Buffer input) {
  int fd = open(name, O_WRONLY | O_EXCL | O_CREAT, 0600);
  size_t at = 0;
  if (fd < 0) return 0;
  while (at < input.len) {
    ssize_t n = write(fd, input.data + at, input.len - at);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    at += (size_t)n;
  }
  if (!close(fd) && at == input.len) return 1;
  unlink(name);
  return 0;
}

int command(const Session *s, const char *const args[], Buffer *out) {
  const char *av[48];
  int pipefd[2], status, ok;
  unsigned i;
  pid_t pid, end;
  out->data = NULL;
  out->len = 0;
  av[0] = s->runner;
  for (i = 0; args[i]; ++i) {
    if (i >= 46) return -1;
    av[i + 1] = args[i];
  }
  av[i + 1] = NULL;
  if (pipe(pipefd)) return -1;
  pid = fork();
  if (pid == 0) {
    close(pipefd[0]);
    if (dup2(pipefd[1], STDOUT_FILENO) < 0) _exit(125);
    close(pipefd[1]);
    execv(av[0], (char *const *)av);
    _exit(126);
  }
  close(pipefd[1]);
  ok = pid > 0 && consume(pipefd[0], OUTPUT_CAP, out);
  close(pipefd[0]);
  if (pid < 0) return -1;
  do { end = waitpid(pid, &status, 0); } while (end < 0 && errno == EINTR);
  if (end != pid || !ok || !WIFEXITED(status)) return -1;
  return WEXITSTATUS(status);
}

/* Resolve a command installed as a symlink in PATH to its actual build
   directory. Looking up a bare argv[0] in the working tree is unsafe. */
static int self_path(const char *name, char *out) {
  const char *path;
  if (!name || !*name) return 0;
  if (strchr(name, '/')) return realpath(name, out) != NULL;
  path = getenv("PATH");
  while (path) {
    char file[PATH_CAP];
    size_t n = strcspn(path, ":");
    const char *dir = n ? path : ".";
    int length = snprintf(file, sizeof file, "%.*s/%s", n ? (int)n : 1, dir, name);
    struct stat st;
    if (length > 0 && (size_t)length < sizeof file && !stat(file, &st) &&
        S_ISREG(st.st_mode) && !access(file, X_OK)) return realpath(file, out) != NULL;
    path = path[n] ? path + n + 1 : NULL;
  }
  return 0;
}

/* Refuse a relative base, and one too long to leave room for the files
   inside: macOS allows 1024 bytes for a whole path. Never shorten a base. */
static int work_folder(const char *base) {
  static const char name[] = "/repair-workflow-XXXXXXXX";
  size_t n = base && *base == '/' ? strlen(base) : 0;
  if (!n) return 0;
  while (n && base[n - 1] == '/') --n;
  if (n > 512) return 0;
  memcpy(directory, base, n);
  memcpy(directory + n, name, sizeof name);
  if (mkdtemp(directory)) return 1;
  directory[0] = 0;
  return 0;
}

int setup(Session *s, const char *argv0) {
  char bin[PATH_CAP], *slash;
  if (!self_path(argv0, bin) || !(slash = strrchr(bin, '/'))) return 0;
  *slash = 0;
  if (strlen(bin) + 20 >= PATH_CAP) return 0;
  snprintf(s->runner, PATH_CAP, "%s/repair-runner", bin);
  snprintf(s->checker, PATH_CAP, "%s/langc", bin);
  if (access(s->runner, X_OK) || access(s->checker, X_OK)) return 0;
  if (!work_folder(getenv("TMPDIR")) && !work_folder("/tmp")) return 0;
  strcpy(s->scratch, directory);
  return atexit(cleanup) == 0;
}
void cleanup(void) {
  if (directory[0]) rmdir(directory);
}
