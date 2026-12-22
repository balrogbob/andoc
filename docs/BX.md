# BX, the built-in X server

BX ("Balrog X") is an X11 server built into the POSIX layer
(`--target=x86_64-windows-posix`). A POSIX program that talks X11 (through
Xlib, XCB, or its own code speaking the wire protocol) gets a working display
on Windows without an X server installed: BX runs inside the program and
shows each top-level X window as a Win32 window.

BX was written from the X Window System protocol specification (X11R7, core
protocol and the specifications of the extensions listed under
[Extensions](#extensions)). It contains no code from any other X server or X library.

## Activation

Nothing has to be configured:

- The POSIX layer's `connect()` on an `AF_UNIX` socket asks BX first. BX takes
  connections to `/tmp/.X11-unix/X<n>` (and the abstract name
  `@/tmp/.X11-unix/X<n>`), for any display number, unless that path is a real
  emulated AF_UNIX socket file (a POSIX-layer program that bound it, for
  example another X server built with AndoC), which then wins.
- TCP connections (`DISPLAY=host:0`, `localhost:0`) are never intercepted, so
  a real X server on the network can still be used.
- If `DISPLAY` is unset or empty at startup it is set to `:0`.
- `ANDOC_BX=0` turns BX off: connections go the normal way (and fail with
  `ENOENT` when no emulated socket exists).

BX is in `libandoc_posix.a` and is linked only into programs that use
sockets (`net_sock.c` references it). The driver adds `gdi32` to the import
libraries of every posix program; only the functions actually referenced are
imported, so programs without BX do not import `gdi32.dll`.

## Architecture

| File | Contents |
| --- | --- |
| `runtime/posix/bx_internal.h` | shared types: clients, resources, windows, GCs, hosts |
| `bx_chan.c` | the in-process transport (a px_fdops fd kind) and the connect hook |
| `bx_server.c` | the BX thread, connection setup, request dispatch, replies, errors, events, resource ids |
| `bx_atom.c` | atoms, properties, selections, colormaps and colour names, fonts (cursor font), cursors |
| `bx_ext.c` | the extension registry (name, opcode, event and error numbers, handler, clean-up hooks) and the small extensions: BIG-REQUESTS, XC-MISC, Generic Event |
| `bx_window.c` | the window tree, mapping and configuration, exposures, input events, grabs, focus |
| `bx_draw.c` | GCs, pixmaps and all rendering (lines, arcs, polygons, images, CopyArea/CopyPlane) |
| `bx_host.c` | the Win32 side: host windows, backing stores, the keyboard map, input messages, the clipboard bridge |
| `bx_shm.c` | MIT-SHM |
| `bx_render.c`, `bx_pix.c`, `bx_render.h` | RENDER: pictures, glyph sets and requests; the pixel engine (operators, sampling, gradients, trapezoid coverage) |
| `bx_cursor.c` | colour and animated cursors, cursor images |
| `bx_xfixes.c`, `bx_damage.c`, `bx_shape.c` | XFIXES, DAMAGE, SHAPE |
| `bx_xkb.c` | XKEYBOARD |
| `bx_randr.c` | RANDR and XINERAMA |
| `bx_sync.c` | SYNC |
| `bx_win32.h` | the few Win32 declarations BX needs beyond the POSIX layer's |

- **One server per process, one thread.** The first connection starts the
  BX thread; every connection of the process (from any thread) is a client of
  the same server, so two connections see each other's windows, properties
  and selections, as with a real server. The thread runs the Win32 message
  loop of all BX windows and serves the clients between messages; while the
  user moves or resizes a window (a modal loop in Windows) a timer keeps the
  clients served.
- **Transport.** A connection is an fd whose two directions are in-memory
  byte queues (`bx_chan.c`), not a socket pair: `read`, `write`, `send`,
  `recv`, `poll`, `select`, `shutdown`, `getsockname`/`getpeername`, the
  common `SOL_SOCKET` options and non-blocking mode work as on a socket. Measured with a
  stream of NoOperation requests: 2267 MB/s through BX against 1780 MB/s
  through the layer's `socketpair` (loopback TCP).
- **Setup.** Both byte orders (`'l'` and `'B'`); no authorization is
  required (any protocol name is accepted). One screen whose size is the
  Windows virtual screen, with millimetres from the primary monitor's DPI.
- **Visuals.** The root visual is 24-bit TrueColor (masks ff0000, 00ff00,
  0000ff); a 32-bit TrueColor visual for ARGB windows; pixmap depths 1, 24 and
  32. Pixel data in LSBFirst order is exactly Windows' BGRX, so drawing goes
  straight into DIB sections.
- **Windows.** Every top-level window (child of the root) has a 32 bpp DIB
  section as its backing store; its subwindows are regions of it, clipped by
  the window tree. The HWND is created at the first map. Damage collected
  during a pass over the clients is pushed with `InvalidateRect` and painted
  from the DIB, so a window never flickers or shows half-drawn frames.
- **Exposures** are computed from snapshots of what was visible before and
  after a map, unmap, configure, restack or destroy; the Expose events
  (counts, order, bit gravity, window gravity) are the same as the reference
  server's.
- **Per-monitor DPI.** The process is per-monitor DPI aware (v2 where
  available): X clients draw in device pixels, so a window keeps its pixel
  size when it moves to another monitor, and nothing is scaled by Windows.
- **Robustness.** Malformed requests get the X error the protocol defines;
  a bad length or an oversized request closes only that client; a client that
  does not read its replies is buffered without blocking the server; a
  client that exits or closes its connection has all its resources freed
  (save-set rules, selections, grabs) at once. BX never calls `exit`.

## Coverage

| Area | Status |
| --- | --- |
| Core requests 1-119, 127 | all implemented, with argument checks and errors |
| Windows | InputOutput/InputOnly, all attributes, gravity, backing-store hints accepted, save-set, reparenting, circulation, QueryTree, TranslateCoordinates |
| Properties | all requests incl. RotateProperties, delete-on-read, PropertyNotify |
| Selections | SetSelectionOwner/ConvertSelection/SelectionClear between clients; CLIPBOARD bridged to Windows |
| Events | all core events, SendEvent with propagation, event masks per client, do-not-propagate |
| Input | pointer and keyboard events, active and passive grabs (GrabButton/GrabKey with modifiers and AnyModifier), AllowEvents modes, focus (PointerRoot/None/window, revert-to), QueryPointer, WarpPointer, motion hints |
| Drawing | all GC functions, plane masks, fill styles (solid, tiled, stippled, opaque stippled), clip masks and rectangles, subwindow mode, graphics exposures; points, lines (thin and wide, all cap/join styles, dashes incl. DoubleDash), segments, rectangles, arcs (thin and wide, chord/pie fills), polygons (both fill rules, Complex/Nonconvex/Convex), CopyArea, CopyPlane |
| Images | PutImage/GetImage in Bitmap, XYPixmap and ZPixmap, both byte and bit orders, depths 1, 4, 8, 24 and 32 |
| Colours | TrueColor colormaps: AllocColor, AllocNamedColor, LookupColor (152 X colour names), QueryColors; AllocColorCells/Planes and StoreColors fail with BadAlloc/BadAccess as on a static visual |
| Fonts | only the `cursor` font (glyph cursors become Windows cursors); OpenFont of any other name fails with BadName, ListFonts returns only `cursor`; PolyText/ImageText draw nothing |
| Cursors | glyph cursors mapped to standard Windows cursors; pixmap cursors (CreateCursor) converted to Windows cursors with mask; ARGB and animated cursors through RENDER |
| Keyboard | GetKeyboardMapping from the Windows layout, GetModifierMapping; Change/Set requests fail as the Windows layout is authoritative |
| Extensions | BIG-REQUESTS, XC-MISC, Generic Event, MIT-SHM 1.1, RENDER 0.11, XFIXES 4.0, DAMAGE 1.1, SHAPE 1.1, XKEYBOARD 1.0, RANDR 1.3 (read-only), XINERAMA 1.1, SYNC 3.0; see [Extensions](#extensions) |
| Other | GrabServer, Bell (MessageBeep), keyboard/pointer control and screen saver values stored, access control and hosts accepted, SetCloseDownMode (retained resources outlive the connection) and KillClient (including AllTemporary) |

The reference for exactness is Xvfb (see "How to test"): event traces,
colours and 10 of the 12 drawing scenes of `tests/bx/proto.c` give the same
results; the two others differ in a few pixels (see Gaps).

## Extensions

- **MIT-SHM 1.1** works with the POSIX layer's System V shared memory
  (`shmget`, `shmat`, ...; see `docs/POSIX.md`): Attach, Detach, PutImage with
  completion events, GetImage, shared pixmaps of depths 24 and 32. No fd
  passing (1.2).
- **RENDER 0.11**: the direct formats of depths 1, 4, 8, 24 and 32; all
  Porter-Duff, disjoint, conjoint and PDF blend operators, component alpha;
  repeat modes, transforms, nearest/bilinear/convolution filters; solid,
  linear, radial and conical sources; trapezoids, triangles, glyph sets,
  FillRectangles, colour and animated cursors. Alpha maps are accepted but
  ignored; RecolorCursor does nothing to pixmap cursors; formats with the
  colour channels in another order (xBGR, 16-bit) are not offered.
- **XFIXES 4.0**: regions, selection tracking, cursor images and names, hiding
  the cursor, save-set modes. No pointer barriers (5.0).
- **DAMAGE 1.1** with all four report levels; **SHAPE 1.1** with bounding,
  clip and input shapes. A top-level's bounding shape becomes its window
  region in Windows.
- **XKEYBOARD 1.0**: one keyboard (device 3) with one group and up to four
  levels, made from the Windows layout; the complete GetMap, GetNames,
  GetCompatMap, indicators, controls, state and device information, their
  events, detectable autorepeat. The map, names and indicators cannot be
  changed (BadAccess), locks cannot be set (LatchLockState is ignored), there
  is no geometry, and the repeat rate is Windows' whatever SetControls says.
- **RANDR 1.3 and XINERAMA 1.1** describe the monitors of the Windows desktop:
  each is one CRTC with one output and its current mode. Requests that change
  the configuration fail; when Windows changes it, the root window gets its
  new size and clients get the events (which needs a mapped BX window).
- **SYNC 3.0**: counters, Await and alarms; no system counters, no fences.

## Input mapping

- **Keycodes** are layout independent: scan code + 8 for the main block
  (so `a` on a QWERTY board is keycode 38, as on Linux evdev), and the evdev
  numbers for the extended keys (arrows 111/113/114/116, Home 110, End 115,
  Page Up/Down 112/117, Insert 118, Delete 119, keypad Enter 104, keypad /
  106, right Control 105, right Alt 108, Super 133/134, Menu 135, Print 107,
  Pause 127).
- **Keysyms** come from the current Windows layout with `ToUnicodeEx` (without
  changing the dead-key state): each keycode has 6 keysyms (unshifted,
  shifted, the same for the AltGr group in positions 5-6, i.e. the
  `ISO_Level3_Shift` levels). Characters become Latin-1 keysyms or Unicode
  keysyms (`0x1000000 + code point`); dead keys become the `dead_*` keysyms.
  Keys with no character (function keys, arrows, keypad, modifiers) come from
  a fixed table.
- **Modifiers:** Shift, Lock (Caps Lock), Control, Mod1 = Alt, Mod2 =
  Num Lock, Mod4 = Super (Windows keys), Mod5 = AltGr (`ISO_Level3_Shift`,
  keycode 108). Windows' fake left Control that comes with AltGr is dropped.
- When the Windows layout changes (`WM_INPUTLANGCHANGE`) clients get
  `MappingNotify` (Keyboard) and see the new keysyms.
- **Autorepeat** is reported as on X with detectable autorepeat off: a
  KeyRelease and a KeyPress with the same time for each repeat. A client that
  asks for detectable autorepeat (XKB per-client flags) gets only the
  KeyPress. Switching the XKB control RepeatKeys off drops the repeats.
- **Pointer:** buttons 1-3, wheel as buttons 4/5 (vertical) and 6/7
  (horizontal), one click per 120 units, X1/X2 as buttons 8/9. Enter/Leave
  are generated between BX windows and when the pointer leaves a host window.
  The pointer is captured while a button is down, so drags outside the window
  keep coming.

## Window manager behaviour

BX is its own window manager; windows are not reparented, and clients see
their top-level windows at their position on the screen.

- Top-level windows get a normal Windows frame (`WS_OVERLAPPEDWINDOW`);
  override-redirect windows (menus, tooltips) are frameless topmost tool
  windows that do not take focus.
- Title from `_NET_WM_NAME` (UTF-8) or `WM_NAME`; icon from `_NET_WM_ICON`
  (the sizes closest to the small and large icon).
- `WM_NORMAL_HINTS` minimum and maximum sizes are enforced; when they are
  equal the window cannot be resized or maximized. A window with no
  user/program position is placed by Windows (`CW_USEDEFAULT`).
- `WM_TRANSIENT_FOR` makes the window owned by its parent's host window
  (stays above it, minimizes with it).
- Moving or resizing by the user generates ConfigureNotify (and Expose for
  the new parts) as a window manager would.
- The close button sends `WM_DELETE_WINDOW` when the client lists it in
  `WM_PROTOCOLS`; otherwise the client is disconnected. Alt+F4 does the same.
- Activation sets the X input focus to the window (FocusIn/FocusOut);
  SetInputFocus on another top-level activates its host window.

## Clipboard bridge

The X `CLIPBOARD` selection and the Windows clipboard are one:

- When an X client becomes the owner of `CLIPBOARD`, BX takes the Windows
  clipboard with delayed rendering. When a Windows program pastes, BX asks
  the owner for `UTF8_STRING` (then `STRING`), waits for it (at most 1 s,
  serving the clients meanwhile) and gives Windows `CF_UNICODETEXT`.
- When a Windows program takes the clipboard, the X owner gets SelectionClear.
- A ConvertSelection of `CLIPBOARD` with no X owner reads the Windows
  clipboard: targets `TARGETS`, `TIMESTAMP`, `UTF8_STRING`, `STRING` (Latin-1),
  `TEXT`, `text/plain` and `text/plain;charset=utf-8`.
- `PRIMARY` with no X owner reads the Windows clipboard too; an X owner of
  `PRIMARY` is exported only with `ANDOC_BX_PRIMARY=1` (otherwise every text
  selection would replace the Windows clipboard).
- Line ends are converted (LF in X, CRLF in Windows).

## Performance

Under Wine on Xvfb, 1280x800 frames: PutImage 1190-1455 MB/s, MIT-SHM
1705-1956 MB/s. RENDER (`perf.exe N render`), in million pixels per second:
Src 850, Over 220-240, Over with an 8-bit mask 155-200, bilinear scaling 58,
linear gradient 35; glyphs 1.8-2.1 million per second. Xvfb with a native
client on the same machine: 93, 92, 69, 34, 132-147 and 4.6-6.1.

`tests/bx/perf.c` uploads full 1280x800 frames with PutImage (48-row bands)
and waits for each frame: 1200-2000 MB/s, 290-490 frames per second under
Wine (Xvfb with a native client on the same machine: 4306 MB/s, 1051 fps).
Each frame is also blitted to the screen by Windows.

## Gaps

- Core fonts and text: only the `cursor` font exists; PolyText and ImageText
  draw nothing, OpenFont of other names fails. Clients that render text
  client-side (Xft, Cairo, prettysuite) are unaffected.
- No XInput 2, Composite, Present, DRI or GLX; what the extensions lack is
  listed under [Extensions](#extensions). ARGB (depth 32) windows are drawn opaque.
- Wide dashed lines can differ from Xvfb at joins and in the dash phase
  across a join; some partial thin arcs differ by one pixel at an end point.
- Colour names: 152 names, without the numbered variants (`red1` ... `red4`,
  `gray0` ... `gray100`). `#rrggbb` is parsed by Xlib, not the server, as on
  X.Org.
- No window manager protocols beyond the ICCCM basics above: `_NET_WM_STATE`
  (maximized, fullscreen), `_NET_ACTIVE_WINDOW`, `_NET_SUPPORTED` and
  `_MOTIF_WM_HINTS` (borderless windows) are not interpreted.
- Clipboard: no INCR transfers (large selections are sent whole); only text;
  what an X owner put on the clipboard is lost when the program exits.
- Change/SetKeyboardMapping and SetModifierMapping are refused; the key state
  field of events for modifier keys themselves follows Windows' key state.
- Only top-level windows have HWNDs; a client that embeds foreign windows
  (XEmbed) or another process's windows cannot do so.
- One server per process: two AndoC programs do not share a display.

## How to test

    tests/bx/run.sh                                   # prints "bx: OK"
    PRETTYSUITE=/path/to/prettysuite tests/bx/run.sh  # plus end-to-end checks

`run.sh` needs Wine (through `tests/win/wine.sh`) and Xvfb, and skips with
"bx: SKIP" without Xvfb. It starts two private Xvfb servers: one is the
display Wine uses for the Win32 windows, the other the reference server.
The client programs in `tests/bx/` (built with `--target=x86_64-windows-posix`
and run under Wine) talk to BX:

- `proto.c` (`tests/bx/xproto.h` is a small header-only X client): 75
  checks of setup, atoms, windows, errors, properties, selections between two
  connections in opposite byte orders, SendEvent, cleanup at disconnect,
  drawing, images, BIG-REQUESTS, XC-MISC, keyboard and modifier maps, colours,
  cursors, focus, pointer, GrabServer. It runs in both byte orders.
- The same `proto.c` built with the host compiler runs against the reference
  Xvfb; its `REF` lines (event traces, drawing hashes, colours) must equal
  BX's, apart from the known differences listed in `run.sh`. `BX_DUMP=dir`
  writes each drawing scene as a PPM file.
- `ext.c` (MIT-SHM, XFIXES, DAMAGE, SHAPE, XKEYBOARD, RANDR, XINERAMA, SYNC)
  works the same way. `render.c` draws some 700 small scenes with RENDER; the
  pictures may differ from the reference by 1 per channel (2 for the PDF blend
  modes, and a few pixels at the hard edges of gradients).
- `look.c` with xdotool and xwininfo: a shaped top-level, a click through its
  hole, an ARGB cursor, a held key with detectable autorepeat, XKB state.
- `stress.c`: 100 simultaneous connections, a wrong byte order byte, random
  garbage requests, a zero-length request, 20000 unread replies while another
  client works, 8 threads with their own connections, 50 reconnect cycles,
  and exiting with unread output.
- `perf.c`: the PutImage throughput above.
- With `PRETTYSUITE`: mdpretty is built for posix and natively; its window
  under Wine+BX must be pixel-identical to the native one on Xvfb. editpretty
  is driven with xdotool: typing, Ctrl+A Ctrl+C (checked with `xclip -o` on
  Wine's display, which sees the Windows clipboard), Ctrl+V of text put there
  with `xclip -i` (UTF-8), and Ctrl+S; the saved file is checked. Screenshots
  are written to `tests/out/bx/`.

`tests/bx/xlib.sh` is the test with real client libraries (about 20 s, not part
of `run.sh`): it downloads the sources of libXau, libXdmcp, libxcb, libX11,
libXext and libXrender from the Ubuntu archive, checks their SHA-256, builds
them with andoc and with the host compiler, and runs `xlibdemo.c` on both. The
printed results must be equal and the pictures may differ by 1 per channel. It
prints "skipped" when offline.

`BX_TRACE=1` prints BX's Win32-side trace (clipboard, host windows) to
stderr.
