/* The prettysuite pattern: fork, dup2 both pipe ends onto stdout/stderr in
 * the child, close, execv an andoc-built program that writes to both streams
 * and exits 3; the parent reads the pipe to EOF and waitpid gives
 * WEXITSTATUS 3. Also: a fork whose child calls _exit(7) without exec, a
 * failed exec in the child, and that the parent's fds and environment are
 * untouched by the child's dup2/close/setenv. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int fails;
static void say(const char *s) { write(1, s, strlen(s)); }
static void check(int ok, const char *what) {
  if (!ok) {
    say("FAIL: ");
    say(what);
    say("\n");
    fails++;
  }
}

static int run_proc(char *const argv[], char *log, size_t cap, int *exit_code) {
  int pfd[2];
  if (pipe(pfd) != 0)
    return -1;
  pid_t pid = fork();
  if (pid < 0) {
    close(pfd[0]);
    close(pfd[1]);
    return -1;
  }
  if (pid == 0) {
    dup2(pfd[1], STDOUT_FILENO);
    dup2(pfd[1], STDERR_FILENO);
    close(pfd[0]);
    close(pfd[1]);
    setenv("PX_FORK_CHILD_VAR", "child", 1);
    execv(argv[0], argv);
    const char *msg = "exec failed\n";
    write(STDERR_FILENO, msg, strlen(msg));
    _exit(127);
  }
  close(pfd[1]);
  size_t len = 0;
  for (;;) {
    ssize_t r = read(pfd[0], log + len, cap - 1 - len);
    if (r > 0)
      len += (size_t)r;
    else if (r < 0 && errno == EINTR)
      continue;
    else
      break;
  }
  log[len] = 0;
  close(pfd[0]);
  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  if (WIFEXITED(status))
    *exit_code = WEXITSTATUS(status);
  else if (WIFSIGNALED(status))
    *exit_code = 128 + WTERMSIG(status);
  else
    *exit_code = -1;
  return 0;
}

int main(void) {
  char log[4096];
  int code = -1;
  char *argv[] = {"./pxchild.exe", "both", "3", NULL};
  check(run_proc(argv, log, sizeof log, &code) == 0, "run_proc");
  check(code == 3, "WEXITSTATUS is 3");
  check(strstr(log, "out-line\n") != NULL, "stdout of the child reached the pipe");
  check(strstr(log, "err-line\n") != NULL, "stderr of the child reached the pipe");
  check(getenv("PX_FORK_CHILD_VAR") == NULL, "setenv in the child did not reach the parent");
  struct stat st;
  check(fstat(1, &st) == 0 && fstat(2, &st) == 0, "the parent's stdout/stderr are still open");

  /* without ".exe": found like on Cygwin */
  char *argv2[] = {"./pxchild", "both", "0", NULL};
  check(run_proc(argv2, log, sizeof log, &code) == 0 && code == 0 && strstr(log, "out-line"),
        "execv of a name without .exe");

  /* exec failure: the child writes the message and _exit(127) */
  char *argv3[] = {"./no-such-program", NULL};
  check(run_proc(argv3, log, sizeof log, &code) == 0 && code == 127 && strstr(log, "exec failed"),
        "failed execv: child's message and 127");

  /* fork + _exit without exec */
  int x = 1;
  pid_t pid = fork();
  if (pid == 0) {
    x = 2;   /* vfork semantics: shared memory (not checked either way) */
    _exit(7);
  }
  check(pid > 0, "fork returns a pid");
  int status = -1;
  check(waitpid(pid, &status, 0) == pid, "waitpid on the _exit child");
  check(WIFEXITED(status) && WEXITSTATUS(status) == 7, "_exit(7) status");
  check(waitpid(pid, &status, WNOHANG) < 0 && errno == ECHILD, "reaped: ECHILD");
  (void)x;

  /* a fork child that dies of a signal's default action */
  pid = fork();
  if (pid == 0) {
    raise(SIGTERM);
    _exit(99);
  }
  check(waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM,
        "fork child killed by raise(SIGTERM)");

  /* several in a row, and wait() for any */
  for (int i = 0; i < 3; i++) {
    pid_t p = fork();
    if (p == 0) {
      char *a[] = {"./pxchild.exe", "exit", i == 0 ? "10" : i == 1 ? "11" : "12", NULL};
      execv(a[0], a);
      _exit(127);
    }
  }
  int sum = 0;
  for (int i = 0; i < 3; i++) {
    int s;
    if (wait(&s) > 0 && WIFEXITED(s))
      sum += WEXITSTATUS(s);
  }
  check(sum == 33, "three children via wait()");
  if (!fails)
    say("OK\n");
  return fails != 0;
}
