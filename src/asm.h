// asm.h - the built-in assembler: interface between its core (asm.c), the
// instruction encoders (asm_x86_64.c, asm_arm64.c) and its users: assembly
// files and top-level asm (main.c, parse.c) and asm statements in functions.
#ifndef ANDOC_ASM_H
#define ANDOC_ASM_H

#include "andoc.h"

typedef struct Asm Asm;          // one per object file; opaque to its users
typedef struct AsmSym AsmSym;    // a symbol or local label, defined or not
typedef struct AsmCfi AsmCfi;    // what the .cfi_* directives said

// ---- For the users ---------------------------------------------------------

extern StringArray asm_include_paths;   // -Wa,-I: where .include and .incbin look

char *asm_read_file(char *path);        // as text; NULL if it cannot be read

Asm *asm_new(ObjFile *obj);
Asm *asm_of(ObjFile *obj);       // the one of this object file, made on first use
bool asm_used(ObjFile *obj);     // whether asm_of was called for it

// Where source text comes from, for error messages. An asm statement has the
// token of its template; the message then also shows the line of the template.
typedef struct {
  char *file;    // an assembly file, or NULL
  int line;      // of its first line
  Token *tok;    // the asm statement or declaration, or NULL
} AsmWhere;

// Assembles a file or a top-level asm declaration. It starts in the section the
// last such text ended in, .text at first.
void asm_text(Asm *as, char *text, AsmWhere where);

// Assembles an asm statement of a function at the end of sec. When it returns,
// the bytes for sec are laid out and in sec->data, so the code generator can go
// on after them. Text for other sections (.pushsection) is laid out as well.
// Symbols stay known to later statements of the same Asm.
// label() is asked first for each symbol name: it returns true if the name is a
// label of the function (asm goto), and refer() is then called with the place
// that must hold its address, as for obj_reloc; sec differs from the function's
// for tables in other sections. labels may be NULL.
typedef struct {
  void *ctx;
  bool (*label)(void *ctx, char *name);
  void (*refer)(void *ctx, ObjSection *sec, uint64_t offset, int reloc_type, char *name, int64_t addend);
} AsmLabels;
void asm_statement(Asm *as, ObjSection *sec, char *text, AsmWhere where, AsmLabels *labels);

// Resolves what refers to symbols defined later; call it once, after all code
// and data are in the object file.
void asm_finish(Asm *as);

// ---- For the encoders ------------------------------------------------------

// sym - sub + add; sym or sub or both may be NULL.
typedef struct {
  AsmSym *sym, *sub;
  int64_t add;
  char *modifier;   // "GOTPCREL" of sym@GOTPCREL, "lo12" of :lo12:sym, or NULL
} AsmExpr;

noreturn void asm_error(Asm *as, char *fmt, ...);
void asm_warn(Asm *as, char *fmt, ...);

// The operands of the current instruction are read from as text: *p points into
// a line without comments that ends in '\0'. Blanks are skipped before a token.
bool asm_eat(char **p, char *punct);                  // consumes punct if it is next
char *asm_ident(char **p);                            // a name, or NULL
AsmExpr asm_expr(Asm *as, char **p);                  // operators, symbols, 1f/1b, '.'
bool asm_is_const(AsmExpr *e, int64_t *val);          // known now (also a difference that is)
bool asm_add(AsmExpr *a, AsmExpr b, bool minus);      // a += b or a -= b; false if that is no AsmExpr
char *asm_sym_name(AsmSym *sym);                      // or NULL
uint64_t asm_address(AsmSym *label);                  // in its section; only in finish(), for labels of before

void asm_bytes(Asm *as, void *p, size_t n);           // appends to the current section
void asm_u8(Asm *as, uint8_t v);
void asm_u32(Asm *as, uint32_t v);

// A field at offset bytes from the start of the current instruction whose value
// is e. reloc is the object file's relocation type; the core applies the value
// itself with the encoder's patch() where it is known in the end.
void asm_fixup(Asm *as, int offset, int reloc, AsmExpr e);
// Relocation types from this one on are an encoder's own, for patch(): fields
// that must have a constant value in the end. No object file has them.
#define ASM_OWN_RELOC 0x10000

// A jump with a short and a long form; the core takes the short one where the
// target is in reach (x86 rel8). Each form ends in its displacement.
void asm_jump(Asm *as, uint8_t *small, int nsmall, uint8_t *big, int nbig, int big_reloc, AsmExpr target);

// A symbol without a name (a literal, say), and its definition here.
AsmSym *asm_temp(Asm *as);
void asm_define(Asm *as, AsmSym *sym);
void asm_data(Asm *as, int size, AsmExpr e);          // as .byte ... .quad
void asm_align(Asm *as, uint64_t align);              // filled with zeros
bool asm_float(char **p, int size, uint8_t out[16]);  // a floating number, as .float
ObjSection *asm_section(Asm *as);                     // the current section
void asm_set_section(Asm *as, ObjSection *sec);       // goes to the end of sec
ObjFile *asm_obj(Asm *as);
bool asm_in_c(Asm *as);                               // in an asm of C, not an assembly file

typedef struct {
  // Assembles one instruction; ops is the text after the mnemonic. The core
  // keeps nothing of the line: names that stay must be copied (asm_ident does).
  void (*insn)(Asm *as, char *mnemonic, char *ops);
  // Target directives (.intel_syntax, .arch, .inst, ...); false if unknown.
  bool (*directive)(Asm *as, char *name, char *ops);
  // Puts the value of a relocation of this type at p, whose address is pc.
  // False if it does not fit or the linker must do it.
  bool (*patch)(uint8_t *p, int reloc, uint64_t value, uint64_t pc);
  // The relocation type itself if its field is relative to its own address, else
  // the type for the same field that is (for sym - label), or -1.
  int (*pcrel)(int reloc);
  // The relocation type of a data item of size bytes (.long sym), pc relative
  // or not; -1 if there is none.
  int (*data_reloc)(int size, bool pcrel, char *modifier);
  void (*fill_nops)(uint8_t *p, size_t n);            // .align in code
  // At the end of the file, before the last layout (literal pools); or NULL.
  void (*finish)(Asm *as);
  char *comment;                                      // starts a comment anywhere: "#", "//"
} AsmTarget;
extern const AsmTarget asm_x86_64, asm_arm64;

// ---- asm_cfi.c -------------------------------------------------------------

const AsmTarget *asm_target(Asm *as);
AsmCfi **asm_cfi_data(Asm *as);
// What a relocation against sym names once the sections are written: for a local
// label its section, with the label's place added to *add.
ObjSymbol *asm_reference(Asm *as, AsmSym *sym, int64_t *add);
bool asm_cfi(Asm *as, char *name, char *p);           // a .cfi_* directive; false if unknown
void asm_cfi_finish(Asm *as);
bool asm_cfi_open(Asm *as);

#endif
