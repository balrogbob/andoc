# BP, the POSIX layer (`--target=x86_64-windows-posix`)

BP is licensed under the Apache License, Version 2.0
([LICENSE-APACHE](../LICENSE-APACHE); section 11 of [LICENSE](../LICENSE)).

BP ("Balrog POSIX") is AndoC's POSIX layer for Windows:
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

C++ programs also get `libandocstd.a` and `libandocxx.a`, from the same sources as
on Linux (see [CXX.md](CXX.md)).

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
  - Writing to a pipe with no reader raises `SIGPIPE` and fails with `EPIPE`.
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
| `/dev/urandom`, `/dev/random` | `NUL`; `read` gives random bytes |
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
  - `kill(pid, S)` delivers S (see Signals); a process without a handler for
    it is ended with `TerminateProcess` using that code.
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

## Signals

Signals follow Linux: numbers 1-31 plus real-time signals 34-64 (`SIGRTMIN`
is 34), glibc layouts for `sigset_t` (1024 bits), `siginfo_t`,
`struct sigaction`, `struct sigevent`, `ucontext_t` and
`struct signalfd_siginfo`. The code is in `runtime/posix/sig_*.c` and
`libc_signal.c`.

- **State.** Dispositions are per process; the mask and a pending set are per
  thread; the process has its own pending set. Standard signals coalesce;
  real-time signals queue with their `siginfo` (up to 4096), lowest number
  first. A signal sent to the process goes to a thread that does not block it,
  preferring one that is waiting for it.
- **Default actions.** Terminate and core-dump actions end the process with
  exit code `0x4000DE00 | S`, so a parent sees `WIFSIGNALED`/`WTERMSIG == S`;
  the console modes are restored first. Stop signals (`SIGSTOP`, `SIGTSTP`,
  `SIGTTIN`, `SIGTTOU`) and `SIGCONT` are ignored: there is no job control.
- **When handlers run.** Three ways:
  - *Synchronously*, when the thread is in the layer. Every blocking call
    (`read` of a pipe or console, `poll`, `select`, `accept`, `connect`,
    `waitpid`, `nanosleep`, `sleep`, `pause`, `sigsuspend`, `sigwait*`)
    waits on `__px_sig_event()` as well and runs the handlers itself. It then fails with `EINTR`, or restarts if every
    handler that ran had `SA_RESTART` (`sleep`/`nanosleep` always fail with
    `EINTR` and report the time left, as on Linux).
  - *Asynchronously*, when the thread is running user code. A signal thread
    suspends the target thread, saves its whole context (general registers,
    flags, x87/SSE state and MXCSR), points it at a trampoline on a 16-byte
    aligned stack below the red zone (or on the `sigaltstack` with
    `SA_ONSTACK`) and resumes it. The trampoline runs the handler with a
    `ucontext_t` built from the saved context; changes the handler makes to
    `uc_mcontext` are applied, and the thread continues with `NtContinue`.
    A thread is only interrupted while its instruction pointer is inside the
    executable or the runtime module, outside the layer's locks and wait
    loops; a thread in Windows or another DLL gets the signal at its next
    safe point (the layer call that follows, or when its wait wakes up).
  - *Faults*: access violations, illegal instructions, divide errors,
    breakpoints and stack overflow in user code raise `SIGSEGV`, `SIGILL`,
    `SIGFPE`, `SIGTRAP` (`SIGSEGV` for stack overflow) through a vectored
    exception handler, with `si_addr`, `si_code` and the `REG_TRAPNO`/`REG_ERR`/
    `REG_CR2` registers filled in. A handler can return (after fixing the
    context) or `siglongjmp` out. Without a handler the Windows crash path
    runs, and the parent sees the signal as described under Processes.
- **Between processes.** Each process has a named shared mailbox
  (`Local\andoc-sig-<pid>`, with event `Local\andoc-sigev-<pid>`). `kill` and
  `sigqueue` put the signal (with sender pid/uid and value) in it and the
  target's signal thread delivers it. The mailbox counts as served from the
  moment `sigaction` (or anything else that starts the signal thread)
  returns, so a signal sent after that waits for the handler. The block
  records its process's creation time, so a block left open after its
  process ended is not mistaken for that of a new process with the same pid.
  A process that has no signal thread
  running (no handler installed, nothing to wait for) gets the default action
  directly: ignored if the signal is ignored there, `TerminateProcess` with
  the signal's exit code otherwise. `SIGKILL` always terminates. Processes not
  built with this layer can be killed but receive nothing else.
- **Process groups and sessions.** `setpgid`, `getpgid`, `setsid`, `getsid`,
  `setpgrp` and `getpgrp` are kept in the mailbox. A child inherits its
  parent's group and session. `kill(-pgid, S)`, `killpg` and `kill(0, S)`
  reach every layer process of the group; `kill(-1, S)` reaches every layer
  process of the caller's session except the caller.
- **Inheritance.** A spawned or `exec`ed child gets the parent's signal mask
  and its ignored signals; handlers become `SIG_DFL`. `posix_spawnattr`
  `POSIX_SPAWN_SETPGROUP`, `SETSID`, `SETSIGMASK` and `SETSIGDEF` are honoured.
  In a `fork`/`vfork` child, signal changes are undone when the child execs or
  exits.
- **SIGCHLD.** Raised when a child exits, with `si_pid`, `si_status` and
  `CLD_EXITED` or `CLD_KILLED`. With `SIGCHLD` set to `SIG_IGN` or
  `SA_NOCLDWAIT`, children are reaped automatically and `wait` fails with
  `ECHILD`.
- **SIGPIPE.** Writing to a broken pipe or socket raises `SIGPIPE` on the
  writing thread, then fails with `EPIPE`.
- **Console events.** Ctrl-C raises `SIGINT`, Ctrl-Break `SIGQUIT`, closing
  the console window `SIGHUP`, logoff and shutdown `SIGTERM`. Windows ends the
  process about five seconds after a close event, so a handler has that long.
- **Timers.** `alarm`, `ualarm`, `setitimer`/`getitimer` with `ITIMER_REAL`,
  and `timer_create` on `CLOCK_REALTIME`/`CLOCK_MONOTONIC`/`CLOCK_BOOTTIME`
  with `SIGEV_SIGNAL`, `SIGEV_NONE`, `SIGEV_THREAD` and `SIGEV_THREAD_ID`,
  including `timer_getoverrun`. They run on the signal thread's high
  resolution waitable timer.
- **Waiting for signals.** `sigwait`, `sigwaitinfo`, `sigtimedwait`,
  `sigsuspend`, `pause`, and `signalfd` (readable and pollable; `read`
  returns `struct signalfd_siginfo` records).
- **Other API.** `sigaction`, `signal` (BSD semantics, `SA_RESTART`),
  `sysv_signal`, `sigprocmask`, `pthread_sigmask`, `sigpending`, `raise`,
  `pthread_kill`, `pthread_sigqueue`, `tgkill`, `sigaltstack`, `siginterrupt`,
  `sigsetjmp`/`siglongjmp` (save and restore the mask), the System V
  `sighold`/`sigrelse`/`sigignore`/`sigset`/`sigpause`, `psignal`,
  `psiginfo`, `strsignal`, `sig2str`/`str2sig`.
- **Layer code** that blocks waits on `__px_sig_event()` together with its
  own handles and then calls `__px_sig_check()` (0: nothing ran, 1: restart,
  2: fail with `EINTR`). A loop that does this raises `__px_sig_nointr` for
  its duration; code holding a lock a handler might need does too (the SRW
  lock macros in `px_internal.h` do it automatically).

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
- **System V shared memory** (`<sys/shm.h>`, `<sys/ipc.h>`): `shmget`,
  `shmat`, `shmdt`, `shmctl` and `ftok`, working between processes. A segment
  is a named file mapping object backed by the page file, so it disappears
  when the last process that created, looked up or attached it ends; on Linux
  it would stay until `IPC_RMID`. `SHMLBA` is 64 KiB. Processes that died do
  not count in `shm_nattch`. Permissions are recorded, not enforced. There
  are no System V semaphores or message queues.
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

## Sockets and poll

Sources: `net_sock.c` (sockets), `net_poll.c` (poll, select, eventfd),
`net_inet.c` (address text conversion), `net_netdb.c` (name resolution),
`net_if.c`. Headers: `sys/socket.h`, `netinet/in.h`, `netinet/tcp.h`,
`netinet/ip.h`, `arpa/inet.h`, `netdb.h`, `sys/un.h`, `net/if.h`, `ifaddrs.h`,
`poll.h`, `sys/poll.h`, `sys/select.h`, `sys/eventfd.h`. All constants and
structures are Linux x86_64's (`AF_INET6` = 10, `SOL_SOCKET` = 1, `fd_set` has
1024 bits, `struct addrinfo` in glibc's field order, ...); the runtime
translates to Winsock at the boundary. The default link list contains
`ws2_32` (and `iphlpapi`); only the names the program uses are imported.

### Socket fds

A socket is a description of kind `PX_FD_SOCKET` (the `SOCKET` is in `h`, the
state in `priv`), with read, write, close, poll and ioctl ops. `dup`, `dup2`,
`close`, `read`/`write`, `readv`/`writev`, `fcntl(F_SETFL, O_NONBLOCK)`,
`ioctl(FIONREAD/FIONBIO)` and `fstat` (`S_IFSOCK`) work on them.

- **Blocking is emulated.** The Winsock socket is always non-blocking and has a
  `WSAEventSelect` event. A blocking call tries, and on "would block" waits
  for that event *and* `__px_sig_event()`, then retries; so signals interrupt
  it (`EINTR`, or a restart when the handler has `SA_RESTART`), and
  `SO_RCVTIMEO`/`SO_SNDTIMEO` (a `struct timeval`) end it with `EAGAIN`.
  `O_NONBLOCK` and `MSG_DONTWAIT` mean "do not wait". Event waits are capped
  at 100 ms and retried, as a guard against the edge-triggered Winsock events.
- **Errors.** Winsock errors map to Linux errno values (`WSAEWOULDBLOCK` →
  `EAGAIN`, connect in progress → `EINPROGRESS`, `WSAECONNREFUSED` →
  `ECONNREFUSED`, ...). A failed non-blocking connect is reported by
  `poll` (`POLLOUT|POLLERR|POLLHUP`) and by `SO_ERROR` (read once).
- **SIGPIPE.** `send`/`write` on a connection that was reset or shut down fail
  with `EPIPE` and call `__px_sigpipe()` unless `MSG_NOSIGNAL` is given.
- **Calls.** `socket` (`SOCK_NONBLOCK`, `SOCK_CLOEXEC`), `socketpair`, `bind`,
  `listen`, `accept`, `accept4`, `connect`, `send`, `recv`, `sendto`,
  `recvfrom`, `sendmsg`, `recvmsg` (gather/scatter through a temporary buffer),
  `sendmmsg`, `recvmmsg`, `shutdown`, `getsockname`, `getpeername`,
  `getsockopt`, `setsockopt`, `sockatmark`. `MSG_PEEK`, `MSG_OOB`,
  `MSG_DONTROUTE`, `MSG_WAITALL`, `MSG_DONTWAIT`, `MSG_NOSIGNAL`, `MSG_TRUNC`
  (reported by `recvmsg`) are supported.
- **Options.** `SO_ERROR`, `SO_TYPE`, `SO_DOMAIN`, `SO_PROTOCOL`,
  `SO_ACCEPTCONN`, `SO_REUSEADDR`, `SO_REUSEPORT`, `SO_KEEPALIVE`,
  `SO_BROADCAST`, `SO_RCVBUF`, `SO_SNDBUF`, `SO_RCVTIMEO`, `SO_SNDTIMEO`,
  `SO_LINGER`, `SO_OOBINLINE`, `SO_DONTROUTE`, `SO_PEERCRED` (AF_UNIX),
  `TCP_NODELAY`, `TCP_KEEPIDLE/KEEPINTVL/KEEPCNT`, `IP_TOS/TTL/MULTICAST_*`,
  `IP_ADD_MEMBERSHIP`, `IPV6_V6ONLY`, `IPV6_UNICAST_HOPS`, ... Option numbers are
  translated; a few (`TCP_CORK`, `TCP_QUICKACK`, `SO_PRIORITY`, ...) are
  accepted and ignored. `SO_RCVBUF` is not doubled as on Linux.
- **`SO_REUSEADDR`.** Winsock's option permits port stealing, so it is only
  recorded. Windows' default already lets a listener bind a port whose old
  connections are in `TIME_WAIT` and refuses a second live listener, which is
  what Linux's option gives. `SO_REUSEPORT` is mapped to Winsock's
  `SO_REUSEADDR` (several sockets may bind the same port). Wine does not
  refuse the second listener.
- **IPv6** sockets are dual-stack by default (`IPV6_V6ONLY` = 0), as on
  Linux.
- **Not supported.** Ancillary data (`SCM_RIGHTS`, `SCM_CREDENTIALS`,
  `IP_PKTINFO` cmsgs): `sendmsg` with `msg_control` fails with `ENOTSUP`,
  `recvmsg` returns no control data. Sockets inherited by a spawned child are
  not recognised as sockets there (they appear as pipes). `AF_NETLINK`,
  `AF_PACKET`, `SOCK_SEQPACKET`, AF_UNIX datagram sockets: `EAFNOSUPPORT` /
  `ENOTSUP`.

### AF_UNIX (stream)

Emulated on every Windows (and under Wine) with loopback TCP:

- `bind(path)` binds a hidden TCP socket to `127.0.0.1:0` and creates `path`
  (attribute `SYSTEM`) holding a magic line, the TCP port, a random 128-bit
  secret and the owner's pid. `stat` reports such a file as `S_IFSOCK`;
  `unlink` removes it; binding to an existing path fails with `EADDRINUSE`.
- `connect(path)` reads the file, connects to the port and sends the secret
  and its pid (20 bytes); `accept` checks them and silently drops connections
  with a wrong secret. `connect` to a missing path fails with `ENOENT`, to a
  stale or foreign file with `ECONNREFUSED`. A connect is always completed
  synchronously, even on a non-blocking socket.
- Abstract names (`sun_path[0] == 0`) are files under
  `%TEMP%\andoc-abstract\` named by a hash; they are removed when the bound
  socket is closed, and a stale one (nothing listening) is replaced.
- `getsockname`/`getpeername` return `struct sockaddr_un`; `SO_PEERCRED`
  returns the peer's pid. `socketpair(AF_UNIX, SOCK_STREAM)` is a connected
  loopback pair.
- Before anything else `connect` calls the hook installed with
  `__px_unix_set_connect_hook(h)` (declared in `px_internal.h`; used by a
  built-in X server): an fd >= 0 returned by `h(path, abstract)` replaces the
  connecting socket's description (and `connect` returns 0); `-1` with
  `ENOENT` means "not mine" and the normal path goes on.
- BX, the built-in X11 server, uses that hook: connections to
  `/tmp/.X11-unix/X<n>` go to an X server inside the program that shows its
  windows as Win32 windows (see [BX.md](BX.md)).

### poll, select, eventfd

`poll`, `ppoll`, `select`, `pselect` (`fd_set` of 1024 bits, the `FD_*`
macros) wait with one `WaitForMultipleObjects` over the handles the fds
offer, plus the signal event; a signal handler that runs ends the wait with
`EINTR` (whatever `SA_RESTART` says), and `ppoll`/`pselect` apply their
signal mask around the wait. Readiness by kind:

- files, directories, `NUL`: always ready; bad fds give `POLLNVAL`;
- pipes: `PeekNamedPipe` (data → `POLLIN`, closed write end → `POLLHUP`);
  a write end is always `POLLOUT` (best effort: a full pipe or a closed
  reader is not detected). Pipes have no wait handle, so a poll containing a
  pipe re-checks in slices of 1, 2, 4, 8, 16 ms;
- console input: ready when a key-down character is queued (a complete line in
  line mode), unless the terminal layer supplies its own `ops->poll`;
- sockets: `select` per socket plus the socket's event; a socket polled for
  `POLLOUT` that is not writable is re-checked in slices;
- other kinds supply `ops->poll` (eventfd, pty masters, ...).

`eventfd` (`EFD_NONBLOCK`, `EFD_CLOEXEC`, `EFD_SEMAPHORE`, `eventfd_read`,
`eventfd_write`) is a counter with an event; `poll` sees it.
Timeouts are accurate to about 20 ms. `select` updates its timeout argument
with the time left, as Linux does.

### Name resolution

`getaddrinfo` handles numeric hosts (all `inet_aton` forms and IPv6 text with
`%scope`), numeric and built-in service names, `AI_PASSIVE`, `AI_CANONNAME`,
`AI_NUMERICHOST`, `AI_NUMERICSERV`, `AI_V4MAPPED`; `AI_ADDRCONFIG` is accepted
and ignored. `localhost` is answered locally (127.0.0.1 first, then ::1).
Other names go to Winsock's `GetAddrInfoW` (UTF-8 to UTF-16). With no socket
type, one result per address and per type (stream, datagram, raw) is
returned, as glibc does. `getnameinfo` (reverse lookup through
`GetNameInfoW`), `gethostbyname`, `gethostbyname2`, `gethostbyaddr` and their
`_r` forms, `h_errno`, `gai_strerror`, `hstrerror` are provided. The service
and protocol databases (`getservbyname`, `getservbyport`, `getprotobyname`,
`getprotobynumber`, `getservent`, ...) are small built-in tables.
`inet_pton`, `inet_ntop`, `inet_aton`, `inet_addr`, `inet_network`,
`inet_ntoa`, `inet_makeaddr/netof/lnaof` and the byte-order functions are
written without Winsock and match glibc's results and formats.
Interfaces: `getifaddrs`, `if_nametoindex`, `if_indextoname`, `if_nameindex`
describe only the loopback interface (`lo`, index 1).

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

- Signals: no job control (stop signals and `SIGCONT` are ignored);
  `ITIMER_VIRTUAL`, `ITIMER_PROF` and CPU-time clocks for `timer_create` fail
  with `ENOTSUP`; asynchronous delivery preserves SSE but not the upper halves
  of AVX registers, so a handler that uses AVX can corrupt the interrupted
  code's YMM state; a thread running in Windows or a foreign DLL gets its
  signal only when it comes back into the executable or the layer; blocking
  pipe writes and `pthread_cond_wait` are not interrupted; while handlers are
  installed a blocking pipe read polls the pipe (`PeekNamedPipe`) every few
  milliseconds; after a stack overflow the guard page is not re-armed, so a
  second overflow kills the process; a process with no signal thread gets the
  default action from the sender, which can race with a handler it is
  installing at that moment.
- `fork` is vfork-like (see above). `exec` outside a fork child keeps an
  intermediate process.
- `mkfifo` fails with `ENOSYS`. Unix permissions are not stored.
- Whether symbolic links work depends on Windows Developer Mode. Under Wine
  they currently fail with `EPERM`.
- Sockets: no ancillary data (`SCM_RIGHTS`); AF_UNIX datagram and seqpacket
  sockets are missing; sockets inherited by a spawned child are seen as pipes;
  `getifaddrs` shows only the loopback interface; a poll on a pipe's write end
  cannot tell that the reader has gone; `AI_ADDRCONFIG` is ignored.
- Terminals: the control characters other than `VINTR`, `VQUIT` and `VSUSP`
  (`VERASE`, `VKILL`, `VEOF`, ...) are not interpreted (in canonical mode
  Windows' editor decides, and end of file is Ctrl-Z); `ICRNL` cannot be
  turned off in canonical mode; XON/XOFF, parity and baud rates are only
  recorded; `SIGWINCH` is raised only while the program reads or polls the
  console; no controlling-terminal or job-control semantics (`SIGTTIN`,
  `SIGTTOU`, `setsid` and `TIOCSCTTY` are accepted and do nothing). The
  console and ConPTY paths have been verified only by unit tests of their
  logic and under Wine (which has no console here), not on a real console.
