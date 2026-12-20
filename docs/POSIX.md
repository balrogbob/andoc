# The POSIX layer (`--target=x86_64-windows-posix`)

`--target=x86_64-windows-posix` builds Windows x64 executables from POSIX C
code. The programs are ordinary PE files. They use the Microsoft x64 calling
convention, so they can call Win32 directly. The C environment they see is
Linux-like:

- `long` is 64 bits (LP64), and `wchar_t` is 32 bits.
- `__ANDOC_POSIX__` and `__ANDOC_WINDOWS__` are defined; `_WIN32` is not.
- Headers come from `include/` and then `include/posix/`. The Windows headers
  are not on the default search path. `<windows.h>` still works with
  `-idirafter include/windows`; there, `WCHAR` is 16 bits and `TEXT("x")` is
  `u"x"`.
- Struct layouts, flag values, errno numbers and signal numbers match Linux
  x86_64.

Everything lives in one static library,
`lib/x86_64-windows-posix/libandoc_posix.a`, built by `make rt` (target
`rt-posix`). The driver links it before `ucrtbase`, `kernel32`, `advapi32` and
`user32`, using the import lists in `lib/x86_64-windows`. The usual Unix
libraries (`-lpthread -lm -ldl -lrt -lc`) are accepted and ignored, because
everything is in the one archive.

The sources are in `runtime/posix/`:

| Prefix | Owner | Contents |
| --- | --- | --- |
| `core_*` | core | startup, fds, files, processes and the rest of the OS interface |
| `libc_*` | libc | the C library |
| `pthread_*`, `thrd_*` | threads | threads |

Tests are in `tests/posix/<area>/`. Run them with `tests/posix/run.sh`.

## Startup

`mainCRTStartup` (in `core_crt0.c`) does the following, in order:

1. Sets up the fd table: fds inherited from the parent first, then the
   standard handles.
2. Makes a UTF-8 copy of the environment.
3. Sets the console code pages to UTF-8.
4. Builds a UTF-8 `argv` from the wide command line, using the Microsoft
   splitting rules.
5. Sets `program_invocation_name` and `program_invocation_short_name`.
6. Registers the `.fini_array` walk with `atexit`, then runs `.init_array`.
7. Calls `exit(main(argc, argv, environ))`.

## File descriptors

An fd refers to a reference-counted open file description. That description
holds a Win32 `HANDLE`, the open flags and the kind of object: file,
directory, pipe, console, `NUL`, or another layer's type such as a socket.

- `dup` and `dup2` share the description, as on Linux.
- Handles are created non-inheritable. `FD_CLOEXEC` only decides which fds a
  spawned child receives.
- Console output is written as UTF-16 with `WriteConsoleW`, so UTF-8 text
  appears correctly. Console input is read with `ReadConsoleW` and returned
  as UTF-8.
- Pipes are anonymous pipes with a 64 KiB buffer.
  - `O_NONBLOCK` reads use `PeekNamedPipe` and fail with `EAGAIN` when there
    is no data.
  - Writing to a pipe with no reader fails with `EPIPE`. **No `SIGPIPE` is
    raised.**
- `fcntl` record locks map to `LockFileEx`. `flock` locks the whole file.
- `O_TMPFILE` creates a hidden delete-on-close file in the given directory.

Other layers add fds with `__px_fdesc_new` and `__px_fd_install`, declared in
`runtime/posix/px_internal.h`. Each kind supplies `px_fdops`: read, write,
close and fstat.

## Paths

Programs see `/`-separated UTF-8 paths. They are converted to Windows wide
paths as follows:

| POSIX path | Windows path |
| --- | --- |
| `C:/x`, `C:\x` | unchanged |
| `/c/x`, `/cygdrive/c/x` | `C:\x` |
| `/tmp` | `GetTempPathW()` |
| `/dev/null` | `NUL` |
| `/dev/tty` | `CONIN$` (for reading) or `CONOUT$` (for writing) |
| `/dev/stdin`, `/dev/stdout`, `/dev/stderr`, `/dev/fd/N` | `dup` of that fd |
| `/proc/self/exe` | the executable's path (`readlink` only) |
| `/proc/self/cwd`, `/proc/self/fd/N` | the matching path (`readlink` only) |
| any other absolute path, such as `/x` | the root of the current drive |
| relative paths | relative to the current directory |

`getcwd`, `realpath` and `readdir` return `C:/x/y` style paths. Like Cygwin,
`stat`, `access` and the exec functions fall back from `prog` to `prog.exe`.

`st_mode` has execute bits when the file:
- ends in `.exe`, `.com`, `.bat`, `.cmd` or `.sh`, or
- starts with `#!` or `MZ`.

`chmod` can only change the read-only attribute. The `chown` functions do
nothing and succeed.

`symlink` uses `CreateSymbolicLinkW` in unprivileged mode. It fails with
`EPERM` when Windows (or Wine) does not create the link. `readlink` reads
symbolic links and junctions. `link` makes hard links.

## Environment

The environment is a UTF-8 array, `environ`. `setenv`, `unsetenv` and
`putenv` also update the Win32 environment.

- At startup, `PATH` is rewritten in POSIX form (`/c/x:/d/y`). It is
  converted back to Windows form (`C:\x;D:\y`) for children.
- `HOME` is set from `USERPROFILE` (as `C:/Users/name`) when it is missing.
- The environment block passed to a child is sorted, as Windows requires.

## Processes

- **`posix_spawn` / `posix_spawnp`.** These call `CreateProcessW`. The child
  gets fds 0 to 2 as its standard handles. Every other fd without
  `FD_CLOEXEC` is passed in `STARTUPINFO.lpReserved2`, using the layout that
  msvcrt and ucrt read, so non-andoc programs also get them. Only those
  handles are inherited (`PROC_THREAD_ATTRIBUTE_HANDLE_LIST`). Supported file
  actions:
  - `adddup2`
  - `addclose`
  - `addopen`
  - `addchdir_np`
  - `addfchdir_np`
  - `addclosefrom_np`

  A `#!` script runs through its interpreter. `/usr/bin/env X` finds `X` in
  `PATH`.
- **Command lines.** Command lines are quoted so that the Microsoft argument
  rules give the child back the exact `argv`.
- **`system` and `popen`.** These use `sh -c` when `sh` is in `PATH`, and
  `cmd.exe /d /s /c` otherwise.
- **Waiting.** `waitpid`, `wait`, `wait3`, `wait4` and `waitid` work on the
  children this process started. They support `WNOHANG`, pid `-1`, and
  `ECHILD`.
- **Exit status.** A child that exits with code N gives `WIFEXITED` and
  `WEXITSTATUS == N`. A child killed by signal S gives `WIFSIGNALED` and
  `WTERMSIG == S`.
  - Being killed by S is encoded as exit code `0x4000DE00 | S`
    (`PX_SIGNAL_EXIT_CODE`).
  - `kill(pid, S)` ends the process with `TerminateProcess` using that code.
  - `kill(pid, 0)` only checks that the process exists.
  - Windows crash codes map to signals:

    | NTSTATUS | Signal |
    | --- | --- |
    | access violation | `SIGSEGV` |
    | illegal instruction | `SIGILL` |
    | divide by zero | `SIGFPE` |
    | Ctrl-C exit | `SIGINT` |
    | fail-fast (`0xC0000409`, used by ucrt `abort`) | `SIGABRT` |
    | breakpoint | `SIGTRAP` |

### fork

Windows cannot copy a process, so `fork()` behaves like `vfork()`. `fork` and
`vfork` are macros over a setjmp-like primitive.

1. `fork()` returns 0 at once, and the program keeps running as the "child",
   in the same process.
2. The child gets a private copy of the fd table. `dup2`, `close`, `chdir`
   and `setenv` act on the child's copy.
3. `execv`/`execvp`/... then starts the real program with those fds, restores
   the parent's fds, environment and directory, and returns into the
   `fork()` call, which now returns the child's pid.
4. `_exit(n)` in the child does the same without starting a program. The pid
   it reports belongs to an already-exited child whose status is n.

This covers the usual `fork` → `dup2` → `exec` / `_exit` pattern. It does not
cover:
- a child that keeps running its own code alongside the parent;
- a child whose memory writes must not be seen by the parent;
- a child that returns from the function that called `fork`.

`pthread_atfork` handlers never run. The real `fork` and `vfork` functions,
reached through `(fork)()`, fail with `ENOSYS`.

### exec outside a fork child

Windows cannot replace a running image. Called outside a fork child, `exec`:

1. starts the new program;
2. closes this process's fds;
3. ignores Ctrl-C;
4. waits for the program;
5. exits with its status.

The pid seen by the caller's parent is therefore that of the intermediate
process.

## Memory, time, libraries and identity

- **`mmap`.**
  - Anonymous mappings use `VirtualAlloc`.
  - File mappings use `CreateFileMappingW` and `MapViewOfFile`. Offsets must
    be multiples of the 64 KiB allocation granularity, or of the page size
    within the first 64 KiB.
  - `MAP_SHARED` stays coherent with `read` and `write`. `MAP_PRIVATE` is
    copy-on-write.
  - A mapping cannot extend past the end of the file.
  - `munmap` unmaps whole mappings only.
  - `mprotect`, `msync` and `mremap` are supported.
  - `shm_open` uses files in `/tmp/.px_shm/`.
- **Clocks.** `CLOCK_REALTIME` uses the precise system time and
  `CLOCK_MONOTONIC` uses `QueryPerformanceCounter`. The process and thread CPU
  clocks are supported. The sleep functions loop until the monotonic deadline
  has passed, so they never return early.
- **dlfcn.**
  - `dlopen` uses `LoadLibraryW`. A name without a suffix gets `.dll`.
    `dlopen(NULL)` returns the executable.
  - `dlsym` uses `GetProcAddress`. `RTLD_DEFAULT` and `RTLD_NEXT` search all
    loaded modules.
  - `dladdr` reports the module.
- **Identity.**
  - Users: uid 1000 is the Windows user, with `HOME` as its home directory
    and `/bin/sh` as its shell. uid 0 is `root`.
  - Groups: gid 1000 is the user's group, and gid 0 is `root`.
  - The set*id calls succeed only for the current ids.
  - `uname` gives `sysname` `Windows`, the Windows version as `release`, and
    `x86_64` as `machine`.
  - `sysconf`, `getrlimit` and `getrusage` report real values where Windows
    has them.

## Known gaps

- No `SIGPIPE`. `alarm`, `setitimer` and `pause` are stubs. Signals are
  delivered only within the process; see the libc layer.
- `fork` is vfork-like (see above). `exec` outside a fork child keeps an
  intermediate process.
- `mkfifo` fails with `ENOSYS`. Unix permissions are not stored.
- Whether symbolic links work depends on Windows Developer Mode. Under Wine
  they currently fail with `EPERM`.
- `poll`, `select`, sockets and terminals belong to the next layer.
