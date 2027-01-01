# BX, the built-in X server

BX is licensed under the Apache License, Version 2.0
([LICENSE-APACHE](../LICENSE-APACHE); section 11 of [LICENSE](../LICENSE)).

BX ("Balrog X") is an X11 server built into BP, the POSIX
layer (`--target=x86_64-windows-posix`, see `docs/POSIX.md`). A POSIX program that talks X11 (through
Xlib, XCB, or its own code speaking the wire protocol) gets a working display
on Windows without an X server installed: BX runs inside the program and
shows each top-level X window as a Win32 window.

BX was written from the X Window System protocol specification (X11R7, core
protocol and the specifications of the extensions listed under
[Extensions](#extensions)). It contains no code from any other X server or X library.

## Activation

Nothing has to be configured:

- BP's `connect()` on an `AF_UNIX` socket asks BX first. BX takes
  connections to `/tmp/.X11-unix/X<n>` (and the abstract name
  `@/tmp/.X11-unix/X<n>`), for any display number, unless that path is a real
  emulated AF_UNIX socket file (a BP program that bound it, for
  example another X server built with AndoC), which then wins.
- TCP connections (`DISPLAY=host:0`, `localhost:0`) are never intercepted, so
  a real X server on the network can still be used.
- If `DISPLAY` is unset or empty at startup it is set to `:0`.
- `ANDOC_BX=0` turns BX off: connections go the normal way (and fail with
  `ENOENT` when no emulated socket exists).
- `ANDOC_BX=shared` puts several processes on one display (see "Shared
  display").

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
| `bx_atom.c` | atoms, properties, selections, colormaps and colour names, the cursor font, cursors |
| `bx_ext.c` | the extension registry (name, opcode, event and error numbers, handler, clean-up hooks) and the small extensions: BIG-REQUESTS, XC-MISC, Generic Event |
| `bx_window.c` | the window tree, mapping and configuration, exposures, input events, grabs, focus |
| `bx_draw.c` | GCs, pixmaps and all rendering (lines, arcs, polygons, images, CopyArea/CopyPlane) |
| `bx_host.c` | the Win32 side: host windows, backing stores, the keyboard map, input messages, layered (ARGB) windows |
| `bx_font.c` | core fonts, rasterised by GDI from the installed Windows fonts |
| `bx_wm.c` | the window manager: EWMH, ICCCM and Motif hints to and from Win32 |
| `bx_clip.c`, `bx_image.c` | the clipboard bridge and drops from Windows; the PNG and BMP conversion it needs |
| `bx_desk.c` | the desktop settings as X resources |
| `bx_share.c` | `ANDOC_BX=shared`: other processes on this server |
| `bx_shm.c` | MIT-SHM |
| `bx_render.c`, `bx_pix.c`, `bx_render.h` | RENDER: pictures, glyph sets and requests; the pixel engine (operators, sampling, gradients, trapezoid coverage) |
| `bx_cursor.c` | colour and animated cursors, cursor images |
| `bx_xfixes.c`, `bx_damage.c`, `bx_shape.c` | XFIXES, DAMAGE, SHAPE |
| `bx_xkb.c` | XKEYBOARD |
| `bx_randr.c` | RANDR and XINERAMA |
| `bx_sync.c` | SYNC |
| `bx_win32.h` | the few Win32 declarations BX needs beyond BP's |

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
  Windows virtual screen, with the size in millimetres of the primary monitor.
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
| Selections | SetSelectionOwner/ConvertSelection/SelectionClear between clients; CLIPBOARD and PRIMARY bridged to Windows |
| Events | all core events, SendEvent with propagation, event masks per client, do-not-propagate |
| Input | pointer and keyboard events, active and passive grabs (GrabButton/GrabKey with modifiers and AnyModifier), AllowEvents modes, focus (PointerRoot/None/window, revert-to), QueryPointer, WarpPointer, motion hints |
| Drawing | all GC functions, plane masks, fill styles (solid, tiled, stippled, opaque stippled), clip masks and rectangles, subwindow mode, graphics exposures; points, lines (thin and wide, all cap/join styles, dashes incl. DoubleDash), segments, rectangles, arcs (thin and wide, chord/pie fills), polygons (both fill rules, Complex/Nonconvex/Convex), CopyArea, CopyPlane |
| Images | PutImage/GetImage in Bitmap, XYPixmap and ZPixmap, both byte and bit orders, depths 1, 4, 8, 24 and 32 |
| Colours | TrueColor colormaps: AllocColor, AllocNamedColor, LookupColor (every name of `rgb.txt`, with the shades 1-4 and gray0-100), QueryColors; AllocColorCells/Planes and StoreColors fail with BadAlloc/BadAccess as on a static visual |
| Fonts | OpenFont, ListFonts, ListFontsWithInfo, QueryFont, QueryTextExtents, PolyText8/16, ImageText8/16, font paths; XLFD names with wildcards; see "Core fonts" |
| Cursors | glyph cursors mapped to standard Windows cursors; pixmap cursors (CreateCursor) converted to Windows cursors with mask; ARGB and animated cursors through RENDER |
| Keyboard | GetKeyboardMapping from the Windows layout, GetModifierMapping; Change/Set requests fail as the Windows layout is authoritative |
| Extensions | BIG-REQUESTS, XC-MISC, Generic Event, MIT-SHM 1.1, RENDER 0.11, XFIXES 4.0, DAMAGE 1.1, SHAPE 1.1, XKEYBOARD 1.0, RANDR 1.3 (read-only), XINERAMA 1.1, SYNC 3.0; see [Extensions](#extensions) |
| Other | GrabServer, Bell (MessageBeep), keyboard/pointer control and screen saver values stored, access control and hosts accepted, SetCloseDownMode (retained resources outlive the connection) and KillClient (including AllTemporary) |

The reference for exactness is Xvfb (see "How to test"): event traces,
colours and all drawing scenes of `tests/bx/proto.c` give the same results.
In random scenes a few edge pixels of wide lines and arcs can still differ
(see Gaps).

## Core fonts

- Every glyph is rasterised once by GDI (monochrome) and kept as a bitmap; the
  metrics a client is told are taken from those bitmaps, so they match what is
  drawn.
- `fixed`, `6x13`, `7x13`, `8x13`, `9x15`, `10x20` and the like (also under
  their `-misc-fixed-...` names) have exactly the cell sizes, ascents and
  descents of the X fonts, with the shapes of a Windows monospace font.
- `-adobe-helvetica`, `-times`, `-courier` and the related families are mapped
  to the Windows counterparts, at the usual sizes and scalable. Every
  installed TrueType family is there too, under the foundry `windows`.
- Encodings: `iso8859-1` and `iso10646-1`.

## Extensions

- **MIT-SHM 1.1** works with BP's System V shared memory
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

- BX announces itself with `_NET_SUPPORTING_WM_CHECK` and `_NET_SUPPORTED`,
  and keeps `_NET_CLIENT_LIST`(`_STACKING`), `_NET_ACTIVE_WINDOW`,
  `_NET_WORKAREA`, `_NET_FRAME_EXTENTS`, `_NET_WM_ALLOWED_ACTIONS`,
  `_NET_WM_STATE` and `WM_STATE` current. There is one desktop.
- Top-level windows get a normal Windows frame (`WS_OVERLAPPEDWINDOW`);
  override-redirect windows (menus, tooltips) are frameless topmost tool
  windows that do not take focus. `_NET_WM_WINDOW_TYPE` and
  `_MOTIF_WM_HINTS` change the frame: menus, tooltips and splash screens have
  none, utility windows are tool windows; a client can ask for no decorations
  at all, or for no resizing, minimizing or maximizing.
- `_NET_WM_STATE`, as an initial property or by ClientMessage: maximized
  (one direction alone fills that direction), fullscreen, hidden,
  above, below, skip taskbar, modal, demands attention. `WM_CHANGE_STATE`
  and the `WM_HINTS` initial state minimize.
- `_NET_WM_MOVERESIZE` starts Windows' own move or size loop (client-side
  title bars and borders); `_NET_ACTIVE_WINDOW`, `_NET_CLOSE_WINDOW`,
  `_NET_MOVERESIZE_WINDOW` and `_NET_REQUEST_FRAME_EXTENTS` work as well.
- `_NET_WM_WINDOW_OPACITY` makes the window translucent. `_NET_WM_PING` is
  sent when the close button is pressed.
- **ARGB windows:** a top-level of depth 32 without a frame is a layered
  window shown with its own (premultiplied) alpha; a compositing manager
  selection (`_NET_WM_CM_S0`) is owned, so toolkits use it. A framed one lets
  the desktop show through by way of DWM.
- Title from `_NET_WM_NAME` (UTF-8) or `WM_NAME`; icon from `_NET_WM_ICON`
  (the sizes closest to the small and large icon).
- `WM_NORMAL_HINTS` minimum and maximum sizes are enforced; when they are
  equal the window cannot be resized or maximized. Resize increments, aspect
  ratios and the window gravity are respected. A window with no
  user/program position is placed by Windows (`CW_USEDEFAULT`).
- `WM_TRANSIENT_FOR` makes the window owned by its parent's host window
  (stays above it, minimizes with it).
- Moving or resizing by the user generates ConfigureNotify (and Expose for
  the new parts) as a window manager would.
- The close button sends `WM_DELETE_WINDOW` when the client lists it in
  `WM_PROTOCOLS`; otherwise the client is disconnected. Alt+F4 does the same.
- Activation sets the X input focus to the window (FocusIn/FocusOut), or
  sends `WM_TAKE_FOCUS`, as the client's `WM_HINTS` and `WM_PROTOCOLS` say;
  SetInputFocus on another top-level activates its host window.

## Clipboard bridge

The X `CLIPBOARD` selection and the Windows clipboard are one:

| X target | Windows format |
| --- | --- |
| `UTF8_STRING`, `STRING`, `TEXT`, `text/plain` (`;charset=utf-8`) | `CF_UNICODETEXT` |
| `text/html` | `HTML Format` |
| `text/uri-list`, `x-special/gnome-copied-files` | `CF_HDROP` |
| `image/png`, `image/bmp` | `PNG`, `CF_DIBV5`, `CF_DIB` |

- When an X client becomes the owner of `CLIPBOARD`, BX fetches its text, HTML
  and file list at once and puts them on the Windows clipboard, where they
  stay when the program has ended. An image is promised and converted when a
  program pastes it, or at exit when the client asks for `SAVE_TARGETS`
  (BX is the `CLIPBOARD_MANAGER`); a client that exits without doing so takes
  its image with it.
- When a Windows program takes the clipboard, the X owner gets SelectionClear.
- A ConvertSelection of `CLIPBOARD` with no X owner reads the Windows
  clipboard; `TARGETS`, `TIMESTAMP` and `MULTIPLE` are answered too.
- Contents over 1 MiB go by `INCR`, in both directions.
- `PRIMARY` with no X owner reads the Windows clipboard too; an X owner of
  `PRIMARY` is exported only with `ANDOC_BX_PRIMARY=1` (otherwise every text
  selection would replace the Windows clipboard).
- Line ends are converted (LF in X, CRLF in Windows).
- What password managers mark as not for clipboard histories stays marked.

**Drag and drop.** Files, text and HTML dragged from a Windows program over a
window with `XdndAware` are offered with XDND version 5.

## Desktop settings

BX sets `RESOURCE_MANAGER` on the root window from the Windows settings, as a
session's `xrdb` would: `Xft.dpi`, `Xft.antialias`, `Xft.hinting`,
`Xft.hintstyle`, `Xft.rgba` and `Xcursor.size`. It is updated (with
PropertyNotify) when the settings or the monitor's DPI change. Lines a client
adds are kept. The screen's size in millimetres is the monitor's own when
Windows knows a plausible one.

## Shared display

With `ANDOC_BX=shared` in the environment of all of them, BP
programs share one display: the first that connects serves the emulated
socket `/tmp/.X11-unix/X<n>` (n from `DISPLAY`) for the others, whose
windows, properties and selections are then on its server.

- **The server lives in the first process.** When that exits, the display ends:
  the windows of the other programs close and they lose their connection, as
  when an X server exits. Start a program that stays first.
- A program started without `ANDOC_BX` joins a shared display that exists; a
  socket file that a crashed process left behind is ignored (and replaced by
  the next `shared` one).
- The other processes are connected through loopback TCP, with the secret of
  the emulated socket (only who can read the user's socket file gets in).
  Uploads are slower than in process: 200-500 MB/s instead of 1400.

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

- Core fonts: the shapes of the fixed-cell fonts are those of a Windows font,
  not of the X bitmap fonts; no character sets besides `iso8859-1` and
  `iso10646-1`.
- No XInput 2, Composite, Present, DRI or GLX; what the extensions lack is
  listed under [Extensions](#extensions).
- Arcs are always drawn solid (no dashes) with butt ends and without joins
  between them. Wide lines, dashes and arcs of random shapes can differ from
  Xvfb in single edge pixels; thin arcs of very narrow ellipses too.
- `#rrggbb` is parsed by Xlib, not the server, as on X.Org.
- Window management: one desktop; no `_NET_WM_SYNC_REQUEST`, struts or
  XSETTINGS (toolkits read the X resources instead).
- SHAPE input regions are not applied to layered (frameless ARGB) windows.
- Clipboard: nothing can be dragged from an X window to a Windows program.
- Not tested on real Windows so far, only written for it (Wine cannot show
  them): framed ARGB windows, the flashing taskbar button, taskbar visibility,
  a DPI change by moving to another monitor.
- Change/SetKeyboardMapping and SetModifierMapping are refused; the key state
  field of events for modifier keys themselves follows Windows' key state.
- Only top-level windows have HWNDs; a client that embeds foreign windows
  (XEmbed) or another process's windows cannot do so.
- One server per process, unless `ANDOC_BX=shared`.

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
  BX's (`KNOWN_DIFF` in `run.sh` could except some; it is empty). `BX_DUMP=dir`
  writes each drawing scene as a PPM file.
- `ext.c` (MIT-SHM, XFIXES, DAMAGE, SHAPE, XKEYBOARD, RANDR, XINERAMA, SYNC)
  works the same way. `render.c` draws some 700 small scenes with RENDER; the
  pictures may differ from the reference by 1 per channel (2 for the PDF blend
  modes, and a few pixels at the hard edges of gradients).
- `look.c` with xdotool and xwininfo: a shaped top-level, a click through its
  hole, an ARGB cursor, a held key with detectable autorepeat, XKB state.
- `font.c`: 109 checks of the core fonts; the description of `fixed` must be
  the same as Xvfb's.
- `wm.c`: 63 checks of the window manager; once more with openbox managing
  Wine's windows when it is installed.
- `clip.c`: 34 checks of the clipboard formats, INCR, SAVE_TARGETS and OLE
  drops.
- `share.c`: 16 checks with several processes on a shared display.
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
