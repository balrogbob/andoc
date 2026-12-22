/* String and character literals: escapes, prefixes (L u U u8), concatenation,
 * sizes, and the arrays they initialize. Plain char signedness is not tested
 * here; only values that are the same for signed and unsigned char. */
#include "test.h"

static const char *s_escapes = "tab\there\nnl\\bs\"q\'\?";

static void t_escapes(void) {
    ASSERT(9, '\t');
    ASSERT(10, '\n');
    ASSERT(13, '\r');
    ASSERT(12, '\f');
    ASSERT(11, '\v');
    ASSERT(8, '\b');
    ASSERT(7, '\a');
    ASSERT(92, '\\');
    ASSERT(39, '\'');
    ASSERT(34, '"');
    ASSERT(63, '\?');
    ASSERT(0, '\0');
    ASSERT(65, '\101');
    ASSERT(65, '\x41');
    ASSERT(127, '\177');
    ASSERT(0x7F, '\x7F');
    ASSERT(0x1B, '\x1b');
    ASSERT(0, '\00');
    ASSERT(8, '\010');
    ASSERT(18, strlen(s_escapes));
    ASSERT(9, s_escapes[3]);
    ASSERT(10, s_escapes[8]);
    ASSERT(92, s_escapes[11]);
    ASSERT(34, s_escapes[14]);
    ASSERT(39, s_escapes[16]);
    ASSERT(63, s_escapes[17]);
}

static void t_octal_hex_in_strings(void) {
    ASSERT(3, strlen("\1\2\3"));
    ASSERT(65, "\x41"[0]);
    ASSERT_STR("AB", "\x41\x42");
    ASSERT(2, strlen("\x41" "B"));
    ASSERT(0, strlen("\0"));
    ASSERT(3, sizeof "a\0b" - 1);
    ASSERT(1, strlen("a\0b"));
    ASSERT('B', "\101\102"[1]);
}

static void t_unicode_escapes(void) {
    /* U+00E9 is UTF-8 C3 A9 in narrow strings */
    ASSERT(2, strlen("\u00e9"));
    ASSERT(0xC3, (unsigned char)"\u00e9"[0]);
    ASSERT(0xA9, (unsigned char)"\u00e9"[1]);
    ASSERT(0xE9, U'\u00e9');
    ASSERT(0x1F600, U'\U0001F600');
}

static void t_sizes(void) {
    ASSERT(4, sizeof "abc");
    ASSERT(1, sizeof "");
    ASSERT(4, sizeof("ab" "c"));
    ASSERT(1, sizeof 'a' == sizeof(int));
    ASSERT(12, sizeof L"ab");
    ASSERT(6, sizeof u"ab");
    ASSERT(12, sizeof U"ab");
    ASSERT(3, sizeof u8"ab");
    ASSERT(4, sizeof L'a');
    ASSERT(2, sizeof u'a');
    ASSERT(4, sizeof U'a');
}

static void t_prefixes(void) {
    ASSERT('x', L"xyz"[0]);
    ASSERT('z', L"xyz"[2]);
    ASSERT(0, L"xyz"[3]);
    ASSERT(0x20AC, L"\u20ac"[0]);
    ASSERT('h', u"hi"[0]);
    ASSERT('i', u"hi"[1]);
    ASSERT(0x1F600, U"\U0001F600"[0]);
    ASSERT(0x41, u"A"[0]);
    ASSERT('a', u8"a"[0]);
    ASSERT(0, u8"a"[1]);
    ASSERT(0xAB, u'\u00ab');
    ASSERT(0x263A, L'\u263A');
}

static void t_concatenation(void) {
    ASSERT_STR("abcdef", "ab" "cd" "ef");
    ASSERT(6, strlen("ab" "cd" "ef"));
    ASSERT_STR("line1\nline2", "line1\n" "line2");
    ASSERT(16, sizeof(L"a" L"b" L"c"));
    ASSERT('x', (L"x" "y")[0]);
    ASSERT('b', u8"a" "b"[1]);
    ASSERT_STR("\"quoted\"\\", "\"quoted\"" "\\");
}

static void t_char_arithmetic(void) {
    ASSERT(25, 'z' - 'a' + 0);
    ASSERT(1, 'a' + 1 == 'b');
    ASSERT('A', 'a' - 32);
    ASSERT(48, '0' + 0);
    ASSERT(7, '0' + 7 - '0');
    char digits[11];
    int i;
    for (i = 0; i < 10; i++) digits[i] = (char)('0' + i);
    digits[10] = 0;
    ASSERT_STR("0123456789", digits);
    ASSERT(9, digits[9] - '0');
}

static void t_string_as_array(void) {
    char buf[8] = "hi";
    ASSERT('h', buf[0]);
    ASSERT(0, buf[2]);
    buf[2] = '!';
    ASSERT_STR("hi!", buf);
    ASSERT('!', "hi!"[2]);
    const char *lit = "abc";
    ASSERT('c', lit[2]);
    ASSERT(3, strlen(lit));
    char *w = (char *)"xyz";
    ASSERT_STR("xyz", w);
}

static void t_wide_string_values(void) {
    unsigned int *wp = (unsigned int *)L"AB";
    ASSERT(0x41, wp[0]);
    ASSERT(0x42, wp[1]);
    ASSERT(0, wp[2]);
    unsigned short *up = (unsigned short *)u"AB";
    ASSERT(0x41, up[0]);
    ASSERT(0x42, up[1]);
    ASSERT(0, up[2]);
    unsigned int *Up = (unsigned int *)U"\u00ff";
    ASSERT(0xFF, Up[0]);
}

static void t_string_compare(void) {
    ASSERT(0, memcmp("abc", "abd", 2));
    ASSERT(1, memcmp("abc", "abd", 3) < 0);
    ASSERT(1, strncmp("abcdef", "abcxyz", 3) == 0);
    ASSERT(1, strcmp("b", "a") > 0);
    ASSERT(1, strcmp("", "a") < 0);
}

static char paren_doc[] = ("one " "two");

static void t_string_initializers(void) {
    ASSERT(8, sizeof(paren_doc));
    ASSERT(0, strcmp(paren_doc, "one two"));
    char nested[] = (("ab")), braced[] = {("cd")}, comma[] = {"ef",};
    ASSERT(3, sizeof(nested));
    ASSERT(0, strcmp(nested, "ab"));
    ASSERT(0, strcmp(braced, "cd"));
    ASSERT(3, sizeof(comma));
    struct { char a[4]; int n; char b[2][3]; } s = {("xyz"), 7, {("p"), "q"}};
    ASSERT(0, strcmp(s.a, "xyz"));
    ASSERT(7, s.n);
    ASSERT(0, strcmp(s.b[1], "q"));
    /* not string initializers: the literal is part of an expression */
    char part[] = {"abc"[1], ("def")[2], *"ghi"};
    ASSERT(3, sizeof(part));
    ASSERT('b', part[0]);
    ASSERT('f', part[1]);
    ASSERT('g', part[2]);
}

int main(void) {
    t_string_initializers();
    t_escapes();
    t_octal_hex_in_strings();
    t_unicode_escapes();
    t_sizes();
    t_prefixes();
    t_concatenation();
    t_char_arithmetic();
    t_string_as_array();
    t_wide_string_values();
    t_string_compare();
    printf("OK\n");
    return 0;
}
