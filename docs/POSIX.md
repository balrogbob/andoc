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
| `tty_*` | terminals | termios, console input modes, ptys |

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
  appears correctly. Console input is returned as UTF-8 (see Terminals).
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

## Terminals

`termios.h`, `sys/termios.h`, `sys/ttydefaults.h`, `pty.h` and the terminal
requests of `sys/ioctl.h` use Linux x86_64 (glibc) values and layouts: `struct
termios` is 60 bytes, `NCCS` is 32, the `TCGETS`/`TCSETS` requests use the
kernel's 36-byte prefix. Sources: `runtime/posix/tty_core.c` (termios, console,
ioctl, `getpass`) and `tty_pty.c` (ptys).

**The console.** A process has one console, so one termios state describes it
whatever fd it is reached through (stdin, stdout, `/dev/tty`). It starts as a
Linux terminal's default (`ICRNL|IXON`, `OPOST|ONLCR`, `ISIG|ICANON|ECHO...`,
`VINTR`=^C, `VEOF`=^D, `VMIN`=1) and follows the real console mode:
`tcgetattr` reads `ISIG`, `ICANON` and `ECHO` back from it. `tcsetattr` maps:

| termios | console mode |
| --- | --- |
| `ISIG` | `ENABLE_PROCESSED_INPUT` (Ctrl-C then arrives as the control event, which the signal layer turns into `SIGINT`) |
| `ICANON` | `ENABLE_LINE_INPUT`; with `ECHO` also `ENABLE_ECHO_INPUT` |
| not `ICANON` | `ENABLE_VIRTUAL_TERMINAL_INPUT`: keys arrive as the escape sequences of a Linux terminal (arrows as `ESC [ A`, Alt+key as `ESC key`); `ECHO` is then done by the layer |
| not `OPOST` or not `ONLCR` | `DISABLE_NEWLINE_AUTO_RETURN` on the output |

The output always has `ENABLE_VIRTUAL_TERMINAL_PROCESSING`. The modes found at
startup are restored by an `atexit` handler; `__px_tty_restore()` does the
same for the signal layer's exit path. `TCSAFLUSH` discards pending input.

Reading the console:

- **Canonical mode** reads lines with `ReadConsoleW` (Windows' own line
  editor, history and all) and returns UTF-8. Before it the read waits for a
  key together with the signal event, so a signal interrupts it with `EINTR`
  (unless `SA_RESTART`); once the user has started typing the line, only
  Ctrl-C ends the read early. Ctrl-Z at the start of a line is end of file
  (not `VEOF`). `O_NONBLOCK` fails with `EAGAIN` until a whole line is typed.
- **Raw mode** reads input records (`ReadConsoleInputW`) and converts keys to
  UTF-8. `VMIN`/`VTIME` follow POSIX: `VMIN`>0 waits for that many bytes (or
  `n`), `VTIME` adds an inter-byte timer that starts after the first byte;
  `VMIN`=0 with `VTIME`>0 is a total timer; both 0 never waits. `O_NONBLOCK`
  returns `EAGAIN` when nothing is queued. The `c_iflag` bits `ICRNL`,
  `INLCR`, `IGNCR` and `ISTRIP` are applied; with `ISIG`, `VINTR`, `VQUIT` and
  `VSUSP` characters post `SIGINT`, `SIGQUIT` and `SIGTSTP`.
- A window-size change raises `SIGWINCH` (when the visible size changed). It
  is noticed while the program reads or polls the console, not while it only
  computes.
- `poll` readiness (`f->ops->poll`) is "a whole line is queued" in canonical
  mode and "at least `VMIN` (or 1) bytes" in raw mode.
- `ioctl`: `TCGETS`, `TCSETS[WF]`, `TCFLSH`, `TCXONC`, `TCSBRK`,
  `TIOCGWINSZ` (the console window), `TIOCSWINSZ` (`EINVAL`: the window
  belongs to the user), `FIONREAD`, `TIOCSCTTY`, `TIOCNOTTY`, `TIOCGPGRP`,
  `TIOCSPGRP` (recorded), `TIOCGSID`, `TIOCOUTQ` (0). `tcdrain`, `tcflow` and
  `tcsendbreak` only check that the fd is a terminal; `tcgetattr` and friends
  on anything else fail with `ENOTTY`.
- `isatty` is true for consoles and for both ends of a pty. `ttyname` of the
  console is `/dev/tty`; `ctermid` gives `/dev/tty`. `getpass` reads from
  `/dev/tty` (else stdin) with echo off and prompts on stderr.

**Ptys (ConPTY).** `posix_openpt`, `getpt`, `grantpt`, `unlockpt`, `ptsname`,
`ptsname_r`, `openpty`, `login_tty` and `forkpty`. A pty is a pseudoconsole
(`CreatePseudoConsole`, found with `GetProcAddress`; where it is missing
`posix_openpt` fails with `ENOSYS`) and two pipes.

- The **master** fd reads the pseudoconsole's output (Windows adds its own
  VT sequences, such as the initial screen clear) and writes its input. It is
  a character device (`fstat`), `isatty` is true, `ttyname` is `/dev/ptmx`.
  `poll` reports `POLLIN` when data is waiting, `POLLOUT` always.
- The **slave** is `"/dev/pts/N"` and can be opened with `open()` after
  `unlockpt` (before, `EIO`); `stat` and `access` of that path are not
  supported. Reading or writing the slave inside this process fails with
  `EIO`: it exists to be handed to a child.
- **Spawning** with the slave as fd 0, 1 or 2 (`posix_spawn` file actions,
  fork-then-exec, `popen`) starts the child with
  `PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE` and no standard handles, so the child
  has a console of its own whose input and output are the master. Other fds of
  the child still travel in the usual way. `forkpty` is a macro in `<pty.h>`
  (fork must run in the caller's frame, see **fork**); called through a pointer
  it fails with `ENOSYS`.
- **Hang-up.** A master read fails with `EIO` (and poll reports `POLLHUP`)
  once a slave has been opened, no slave fd is left in this process and every
  program started on it has exited, after 150 ms for the last output to
  arrive. Closing the master closes the pseudoconsole, which ends the
  programs on it.
- `TIOCGWINSZ`/`TIOCSWINSZ` (the latter resizes the pseudoconsole; the
  default is 80x24), `TIOCGPTN`, `TIOCSPTLCK`, `TIOCGPTPEER` work on a pty.
  Its termios state (`tcgetattr`/`tcsetattr` on either end) is only recorded:
  the program on the slave sees a console and sets its own modes (a POSIX
  program through this same layer). Echo and line editing on a pty are the
  child console's.
- Wine 9 accepts `CreatePseudoConsole` but starts the child without it, so
  `pty_roundtrip` is skipped there; it has not been run on real Windows yet.

## Known gaps

- No `SIGPIPE`. `alarm`, `setitimer` and `pause` are stubs. Signals are
  delivered only within the process; see the libc layer.
- `fork` is vfork-like (see above). `exec` outside a fork child keeps an
  intermediate process.
- `mkfifo` fails with `ENOSYS`. Unix permissions are not stored.
- Whether symbolic links work depends on Windows Developer Mode. Under Wine
  they currently fail with `EPERM`.
- `poll`, `select` and sockets belong to the next layer.
- Terminals: the control characters other than `VINTR`, `VQUIT` and `VSUSP`
  (`VERASE`, `VKILL`, `VEOF`, ...) are not interpreted (in canonical mode
  Windows' editor decides, and end of file is Ctrl-Z); `ICRNL` cannot be
  turned off in canonical mode; XON/XOFF, parity and baud rates are only
  recorded; `SIGWINCH` is raised only while the program reads or polls the
  console; no controlling-terminal or job-control semantics (`SIGTTIN`,
  `SIGTTOU`, `setsid` and `TIOCSCTTY` are accepted and do nothing). The
  console and ConPTY paths have been verified only by unit tests of their
  logic and under Wine (which has no console here), not on a real console.
