# Import lists for Windows DLLs

Each `NAME.def` lists the names a Windows DLL exports (`LIBRARY NAME.dll`,
`EXPORTS`, one name per line, `name DATA` for exported variables). The AndoC
linker reads them as the import libraries of the `x86_64-windows` target:
`-lNAME` finds `libNAME.a` or `NAME.def` in the `-L` directories and
`lib/x86_64-windows/`, and an undefined symbol found in a `.def` becomes an
import (a function gets a `jmp *__imp_foo(%rip)` thunk, `__imp_foo` is the
import slot itself; data must be accessed through `__imp_foo`).

`make rt` copies these files to `lib/x86_64-windows/`.

## Where they come from

The lists were generated from the PE DLLs that **Wine** ships (Debian/Ubuntu
package `wine64`, directory `/usr/lib/x86_64-linux-gnu/wine/x86_64-windows/`)
with `tools/dllexports` (`make tools`), which reads a DLL's export table.
Wine is used only as a convenient source of the export names; nothing from
Wine's code is included. Exports pointing into a non-executable section are
marked `DATA`; forwarded exports are listed as ordinary names.

To regenerate:

    make tools
    tools/wine-defs.sh [/path/to/wine/x86_64-windows]

DLLs that the installed Wine does not ship are skipped. Caveats: Wine exports a
few Wine-specific names that Windows does not have, and may lack a few that
real Windows has; an import of a name missing on the machine that runs the
program fails at load time. A `.def` for a real Windows DLL can be produced the
same way from the real file: `tools/dllexports C:/Windows/System32/foo.dll foo.def`.
