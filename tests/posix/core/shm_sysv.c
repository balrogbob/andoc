/* System V shared memory: within a process, between processes (this program
 * runs itself), keys, removal, errors; ftok. */
#include <stdlib.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "px_check.h"

static int child(int id, key_t key) {
  int id2 = shmget(key, 0, 0);
  if (id2 != id)
    return 11;
  char *p = shmat(id, NULL, 0);
  if (p == (void *)-1)
    return 12;
  if (strcmp(p, "from the parent") || p[99999] != 7)
    return 13;
  strcpy(p, "from the child");
  struct shmid_ds ds;
  if (shmctl(id, IPC_STAT, &ds) < 0 || ds.shm_nattch != 3)
    return 14;
  return 42;   /* exits attached: must not count afterwards */
}

int main(int argc, char **argv) {
  if (argc == 3)
    return child(atoi(argv[1]), (key_t)atoi(argv[2]));
  key_t key = ftok(argv[0], 'x');
  if (key == -1)
    key = ftok(".", 'x');
  CHECK(key != -1, "ftok");
  CHECK((key >> 24 & 0xff) == 'x', "ftok id byte");
  errno = 0;
  CHECK(ftok("no/such/file", 1) == -1 && errno == ENOENT, "ftok of a missing file");

  int id = shmget(key, 100000, IPC_CREAT | IPC_EXCL | 0600);
  CHECK(id >= 0, "shmget create");
  CHECK(shmget(key, 100000, IPC_CREAT | IPC_EXCL | 0600) == -1 && errno == EEXIST, "IPC_EXCL");
  CHECK(shmget(key, 50, IPC_CREAT | 0600) == id, "same key, same id");
  CHECK(shmget(key, 100001, 0600) == -1 && errno == EINVAL, "larger than the segment");
  char *a = shmat(id, NULL, 0), *b = shmat(id, NULL, SHM_RDONLY);
  CHECK(a != (void *)-1 && b != (void *)-1 && a != b, "two attachments");
  CHECK(a[0] == 0 && a[99999] == 0, "zeroed");
  strcpy(a, "from the parent");
  a[99999] = 7;
  CHECK(!strcmp(b, "from the parent"), "attachments share memory");
  struct shmid_ds ds;
  CHECK(shmctl(id, IPC_STAT, &ds) == 0, "IPC_STAT");
  CHECK(ds.shm_segsz == 100000 && ds.shm_nattch == 2 && ds.shm_cpid == getpid() && (ds.shm_perm.mode & 0777) == 0600 &&
          ds.shm_atime != 0,
        "shmid_ds");

  char s1[32], s2[32];
  snprintf(s1, sizeof s1, "%d", id);
  snprintf(s2, sizeof s2, "%d", (int)key);
  pid_t pid = fork();
  if (pid == 0) {
    execl(argv[0], argv[0], s1, s2, (char *)NULL);
    _exit(99);
  }
  int st = 0;
  CHECK(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 42, "child process");
  if (WIFEXITED(st) && WEXITSTATUS(st) != 42)
    printf("child status %d\n", WEXITSTATUS(st));
  CHECK(!strcmp(a, "from the child"), "the child's write is visible");
  CHECK(shmctl(id, IPC_STAT, &ds) == 0 && ds.shm_nattch == 2, "a dead process is not attached");

  CHECK(shmctl(id, IPC_RMID, NULL) == 0, "IPC_RMID");
  CHECK(shmget(key, 100, 0) == -1 && errno == ENOENT, "the key is free after IPC_RMID");
  CHECK(shmctl(id, IPC_STAT, &ds) == 0 && (ds.shm_perm.mode & SHM_DEST), "SHM_DEST while attached");
  char *c = shmat(id, NULL, 0);
  CHECK(c != (void *)-1 && !strcmp(c, "from the child"), "attach after IPC_RMID (as Linux)");
  CHECK(shmdt(a) == 0 && shmdt(b) == 0 && shmdt(c) == 0, "shmdt");
  CHECK(shmdt(a) == -1 && errno == EINVAL, "shmdt twice");
  CHECK(shmat(id, NULL, 0) == (void *)-1 && errno == EINVAL, "gone after the last detach");
  CHECK(shmget(IPC_PRIVATE, 0, IPC_CREAT) == -1 && errno == EINVAL, "size 0");
  int p1 = shmget(IPC_PRIVATE, 10, IPC_CREAT | 0600), p2 = shmget(IPC_PRIVATE, 10, IPC_CREAT | 0600);
  CHECK(p1 >= 0 && p2 >= 0 && p1 != p2, "IPC_PRIVATE");
  CHECK(shmctl(p1, IPC_RMID, NULL) == 0 && shmctl(p1, IPC_RMID, NULL) == -1 && errno == EINVAL, "remove unattached");
  id = shmget(key, 10, IPC_CREAT | 0600);
  CHECK(id >= 0 && shmget(key, 10, 0) == id, "the key can be used again");
  shmctl(id, IPC_RMID, NULL);
  shmctl(p2, IPC_RMID, NULL);
  DONE();
}
