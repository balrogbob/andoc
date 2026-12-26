// link_str.c - keeps one of equal strings.
//
// Compilers put string literals into sections of their own (.rodata.str1.1,
// flags SHF_MERGE and SHF_STRINGS), whose strings a linker may move and share.
// Every file of a C++ library has the messages of the library's inline
// functions, for example.
#include "link_priv.h"

static bool is_string_section(ISec *is) {
  ObjSection *s = is->sec;
  return is->alive && s->kind == SEC_PROGBITS && s->entsize == 1 && s->align <= 1 && !s->nrelocs &&
         (s->flags & (SECF_MERGE | SECF_STRINGS | SECF_WRITE | SECF_EXEC)) == (SECF_MERGE | SECF_STRINGS) &&
         s->data.len && !s->data.data[s->data.len - 1];
}

static ISec *string_isec(ObjSymbol *s) {
  ISec *is = s && s->sec ? s->sec->link_data : NULL;
  return is && is->is_strings ? is : NULL;
}

void merge_strings(void) {
  int n = 0;
  for (int i = 0; i < nisecs; i++)
    n += isecs[i]->is_strings = is_string_section(isecs[i]);
  if (n < 2)
    return;

  // A string is moved together with the symbol in it that relocations name. One
  // that is found by its distance from the start of the section must stay.
  for (int i = 0; i < nisecs; i++)
    for (int k = 0; k < isecs[i]->sec->nrelocs; k++) {
      ObjSymbol *s = isecs[i]->sec->relocs[k].sym;
      ISec *is = string_isec(s);
      if (is && s->type == ST_SECTION)
        is->is_strings = false;
    }
  // Nor can a symbol be moved that is for more than one string.
  for (int f = 0; f < nfiles; f++)
    for (int i = 0; files[f]->obj && i < files[f]->obj->nsyms; i++) {
      ObjSymbol *s = files[f]->obj->syms[i];
      ISec *is = string_isec(s);
      if (is && s->type != ST_SECTION &&
          (s->value >= is->sec->data.len ||
           s->size > strlen((char *)is->sec->data.data + s->value) + 1))
        is->is_strings = false;
    }

  ObjSection *out = xcalloc(1, sizeof(ObjSection));
  *out = (ObjSection){.name = ".rodata.str1.1", .kind = SEC_PROGBITS, .align = 1,
                      .flags = SECF_ALLOC | SECF_MERGE | SECF_STRINGS, .entsize = 1};
  ISec *merged = xcalloc(1, sizeof(ISec));
  merged->sec = out;
  merged->alive = true;
  out->link_data = merged;

  HashMap at = {0};   // string -> its offset + 1
  for (int f = 0; f < nfiles; f++)
    for (int i = 0; files[f]->obj && i < files[f]->obj->nsyms; i++) {
      ObjSymbol *s = files[f]->obj->syms[i];
      ISec *is = string_isec(s);
      if (!is || s->type == ST_SECTION)
        continue;
      char *data = (char *)is->sec->data.data;
      uint64_t start = s->value;
      while (start && data[start - 1])
        start--;
      int len = (int)strlen(data + start) + 1;
      uintptr_t to = (uintptr_t)hashmap_get2(&at, data + start, len);
      if (!to) {
        to = out->data.len + 1;
        buf_write(&out->data, data + start, len);
        hashmap_put2(&at, data + start, len, (void *)to);
      }
      s->value = to - 1 + (s->value - start);
      s->sec = out;
    }

  // The new section takes the place of the first one.
  int m = 0;
  bool placed = false;
  for (int i = 0; i < nisecs; i++) {
    ISec *is = isecs[i];
    if (!is->is_strings) {
      isecs[m++] = is;
      continue;
    }
    is->alive = false;
    if (!placed)
      isecs[m++] = merged;
    placed = true;
  }
  nisecs = m;
}
