/* posix_spawn with file actions, environment inheritance, waitpid statuses,
 * WNOHANG, kill, system and argument quoting. */
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "px_check.h"

extern char **environ;

/* Reads fd to EOF into buf. */
static void read_all(int fd, char *buf, size_t size) {
  size_t n = 0;
  ssize_t k;
  while (n + 1 < size && (k = read(fd, buf + n, size - 1 - n)) > 0)
    n += (size_t)k;
  buf[n] = 0;
}

/* Runs pxchild with argv, stdout captured through a pipe, into buf. */
static int run_capture(char *const argv[], char *buf, size_t size, int *status) {
  int p[2];
  if (pipe(p) < 0)
    return -1;
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, p[1], 1);
  posix_spawn_file_actions_addclose(&fa, p[0]);
  posix_spawn_file_actions_addclose(&fa, p[1]);
  pid_t pid;
  int r = posix_spawn(&pid, "./pxchild.exe", &fa, NULL, argv, environ);
  posix_spawn_file_actions_destroy(&fa);
  close(p[1]);
  if (r) {
    close(p[0]);
    errno = r;
    return -1;
  }
  size_t n = 0;
  ssize_t k;
  while (n + 1 < size && (k = read(p[0], buf + n, size - 1 - n)) > 0)
    n += (size_t)k;
  buf[n] = 0;
  close(p[0]);
  if (waitpid(pid, status, 0) != pid)
    return -1;
  return (int)n;
}

int main(void) {
  char buf[512];
  int st;

  /* environment inheritance */
  CHECK(setenv("PX_SPAWN_VAR", "h\xc3\xa9 there", 1) == 0, "setenv");
  char *a_env[] = {"pxchild", "env", "PX_SPAWN_VAR", NULL};
  CHECK(run_capture(a_env, buf, sizeof buf, &st) > 0 && !strcmp(buf, "h\xc3\xa9 there\n"),
        "setenv is inherited");
  CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "exit 0");
  unsetenv("PX_SPAWN_VAR");
  CHECK(run_capture(a_env, buf, sizeof buf, &st) > 0 && !strcmp(buf, "(unset)\n"),
        "unsetenv is inherited");
  /* an explicit environment */
  {
    char *envp[] = {"PX_ONLY=1", NULL};
    char *a[] = {"pxchild", "env", "PX_ONLY", NULL};
    int p[2];
    pipe(p);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, p[1], 1);
    posix_spawn_file_actions_addclose(&fa, p[1]);
    posix_spawn_file_actions_addclose(&fa, p[0]);
    pid_t pid;
    CHECK(posix_spawn(&pid, "./pxchild.exe", &fa, NULL, a, envp) == 0, "spawn with envp");
    posix_spawn_file_actions_destroy(&fa);
    close(p[1]);
    read_all(p[0], buf, sizeof buf);
    close(p[0]);
    CHECK(!strcmp(buf, "1\n"), "explicit envp");
    waitpid(pid, &st, 0);
  }

  /* arguments with spaces, quotes and backslashes survive */
  char *a_args[] = {"pxchild", "args", "a b", "q\"x", "back\\", "", "t\\\\\"z", NULL};
  CHECK(run_capture(a_args, buf, sizeof buf, &st) > 0 &&
            !strcmp(buf, "[a b][q\"x][back\\][][t\\\\\"z]\n"),
        "argument quoting");

  /* stderr redirected into the same pipe with adddup2(1, 2); exit status 5 */
  {
    int p[2];
    pipe(p);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, p[1], 1);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);
    posix_spawn_file_actions_addclose(&fa, p[0]);
    posix_spawn_file_actions_addclose(&fa, p[1]);
    char *a[] = {"pxchild", "both", "5", NULL};
    pid_t pid;
    CHECK(posix_spawnp(&pid, "./pxchild", &fa, NULL, a, environ) == 0, "spawnp without .exe");
    posix_spawn_file_actions_destroy(&fa);
    close(p[1]);
    size_t n = 0;
    ssize_t k;
    while ((k = read(p[0], buf + n, sizeof buf - 1 - n)) > 0)
      n += (size_t)k;
    buf[n] = 0;
    close(p[0]);
    CHECK(waitpid(pid, &st, 0) == pid, "waitpid");
    CHECK(!strcmp(buf, "out-line\nerr-line\n"), "adddup2 1 to 2");
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 5 && !WIFSIGNALED(st), "WEXITSTATUS 5");
  }

  /* addopen: stdin from a file, stdout to a file */
  {
    int fd = open("spawn_in.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    write(fd, "shout\n", 6);
    close(fd);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "spawn_in.txt", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "spawn_out.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    char *a[] = {"pxchild", "upper", NULL};
    pid_t pid;
    CHECK(posix_spawn(&pid, "./pxchild.exe", &fa, NULL, a, environ) == 0, "spawn with addopen");
    posix_spawn_file_actions_destroy(&fa);
    waitpid(pid, &st, 0);
    fd = open("spawn_out.txt", O_RDONLY);
    ssize_t n = read(fd, buf, sizeof buf - 1);
    buf[n > 0 ? n : 0] = 0;
    close(fd);
    CHECK(!strcmp(buf, "SHOUT\n"), "addopen redirections");
  }

  /* addchdir_np */
  {
    mkdir("spawn_dir", 0755);
    int p[2];
    pipe(p);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, p[1], 1);
    posix_spawn_file_actions_addclose(&fa, p[1]);
    posix_spawn_file_actions_addchdir_np(&fa, "spawn_dir");
    char *a[] = {"pxchild", "cwd", NULL};
    char path[1024];
    getcwd(path, sizeof path);
    strcat(path, "/pxchild.exe");
    pid_t pid;
    CHECK(posix_spawn(&pid, path, &fa, NULL, a, environ) == 0, "spawn with addchdir");
    posix_spawn_file_actions_destroy(&fa);
    close(p[1]);
    read_all(p[0], buf, sizeof buf);
    close(p[0]);
    waitpid(pid, &st, 0);
    CHECK(!strcmp(buf, "spawn_dir\n"), "addchdir");
    rmdir("spawn_dir");
  }

  /* only stdio and dup2'd fds reach the child; O_CLOEXEC fds do not */
  {
    int keep = open("spawn_in.txt", O_RDONLY | O_CLOEXEC);
    int p[2];
    pipe(p);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, p[1], 1);
    posix_spawn_file_actions_adddup2(&fa, keep, 7);
    posix_spawn_file_actions_addclose(&fa, p[1]);
    posix_spawn_file_actions_addclose(&fa, p[0]);
    char *a[] = {"pxchild", "fds", NULL};
    pid_t pid;
    CHECK(posix_spawn(&pid, "./pxchild.exe", &fa, NULL, a, environ) == 0, "spawn fds");
    posix_spawn_file_actions_destroy(&fa);
    close(p[1]);
    size_t n = 0;
    ssize_t k;
    while ((k = read(p[0], buf + n, sizeof buf - 1 - n)) > 0)
      n += (size_t)k;
    buf[n] = 0;
    close(p[0]);
    close(keep);
    waitpid(pid, &st, 0);
    CHECK(!strcmp(buf, "fd 7 open\n"), "only the dup2'd fd is inherited");
  }

  /* WNOHANG, then kill: WIFSIGNALED with WTERMSIG SIGTERM */
  {
    char *a[] = {"pxchild", "sleep", "20000", NULL};
    pid_t pid;
    CHECK(posix_spawn(&pid, "./pxchild.exe", NULL, NULL, a, environ) == 0, "spawn sleeper");
    CHECK(waitpid(pid, &st, WNOHANG) == 0, "WNOHANG on a running child returns 0");
    CHECK(kill(pid, 0) == 0, "kill 0 probes");
    CHECK(kill(pid, SIGTERM) == 0, "kill SIGTERM");
    CHECK(waitpid(pid, &st, 0) == pid, "reap the killed child");
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGTERM && !WIFEXITED(st), "WIFSIGNALED SIGTERM");
    CHECK(waitpid(pid, &st, WNOHANG) < 0 && errno == ECHILD, "ECHILD after reaping");
  }

  /* WNOHANG polling until a short child exits; waitpid(-1) */
  {
    char *a[] = {"pxchild", "exit", "42", NULL};
    pid_t pid;
    posix_spawn(&pid, "./pxchild.exe", NULL, NULL, a, environ);
    pid_t r;
    int spins = 0;
    while ((r = waitpid(-1, &st, WNOHANG)) == 0 && spins++ < 1000) {
      struct timespec ts = {0, 10000000};
      nanosleep(&ts, NULL);
    }
    CHECK(r == pid && WIFEXITED(st) && WEXITSTATUS(st) == 42, "WNOHANG polling to exit 42");
    CHECK(wait(&st) < 0 && errno == ECHILD, "wait with no children: ECHILD");
  }

  /* abort and a raised SIGTERM: the parent sees WIFSIGNALED */
  {
    char *a1[] = {"pxchild", "abort", NULL};
    char *a2[] = {"pxchild", "raise", "15", NULL};
    pid_t pid;
    posix_spawn(&pid, "./pxchild.exe", NULL, NULL, a1, environ);
    CHECK(waitpid(pid, &st, 0) == pid && WIFSIGNALED(st) && WTERMSIG(st) == SIGABRT,
          "abort: WTERMSIG SIGABRT");
    posix_spawn(&pid, "./pxchild.exe", NULL, NULL, a2, environ);
    CHECK(waitpid(pid, &st, 0) == pid && WIFSIGNALED(st) && WTERMSIG(st) == SIGTERM,
          "raise(SIGTERM): WTERMSIG SIGTERM");
  }

  /* spawn errors */
  {
    char *a[] = {"nope", NULL};
    pid_t pid;
    CHECK(posix_spawn(&pid, "./no-such-program.exe", NULL, NULL, a, environ) == ENOENT,
          "posix_spawn of a missing program: ENOENT");
    CHECK(posix_spawnp(&pid, "no-such-program-px", NULL, NULL, a, environ) == ENOENT,
          "posix_spawnp of a missing program: ENOENT");
  }

  /* system() through the shell */
  {
    int r = system("pxchild.exe exit 9");
    CHECK(WIFEXITED(r) && WEXITSTATUS(r) == 9, "system exit status");
    CHECK(system(NULL) != 0, "system(NULL): a shell exists");
  }
  unlink("spawn_in.txt");
  unlink("spawn_out.txt");
  DONE();
}
