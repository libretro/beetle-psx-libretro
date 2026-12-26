/* Final Fantasy VII's patch code names the game's addresses only through
 * ff_addr.h, where each release has its own: a game address written in
 * the code itself is one release's, and another release runs it wrong.
 * Each file given is read without its comments; a word of the console's
 * RAM written as a literal (0x80010000 .. 0x801FFFFF), or in the assembly
 * the high half of one (0x8001 .. 0x801F, for lui), is reported.
 *
 * A minigame's code names the addresses of its own module, which moves by
 * release, through the macros that map them (-m, a list of names): there
 * a word of RAM written as a literal is reported unless it is an
 * argument of one of them, or in the #define of one.
 *
 * And no C file names an entry (ff_entry_...): those are for the core's
 * tables, and one that is written while the game runs has a recompiler
 * drop all the code there is in patch memory, every time.
 *
 * usage: ff_addr_test file...
 *        ff_addr_test -m NAME[,NAME...] file...
 *        (exit 1 on a literal, 2 on a read error) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* the words that are not a release's: the start of the program's RAM (a
 * bound a pointer is checked against) and the field Real probe's base
 * (the test bench's, the same in every release) */
static const unsigned long allowed[] = { 0x80010000UL, 0x80070000UL };

static char *read_all(const char *path)
{
   FILE *f = fopen(path, "rb");
   char *buf;
   long n;

   if (!f)
      return NULL;
   if (fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET))
   {
      fclose(f);
      return NULL;
   }
   buf = (char *)malloc((size_t)n + 1);
   if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n)
   {
      free(buf);
      buf = NULL;
   }
   fclose(f);
   if (buf)
      buf[n] = 0;
   return buf;
}

/* comments become spaces, their newlines kept */
static void strip_comments(char *s)
{
   while (*s)
   {
      if (s[0] == '/' && s[1] == '*')
      {
         s[0] = s[1] = ' ';
         s += 2;
         while (*s && !(s[0] == '*' && s[1] == '/'))
         {
            if (*s != '\n')
               *s = ' ';
            s++;
         }
         if (*s)
         {
            s[0] = s[1] = ' ';
            s += 2;
         }
      }
      else if (s[0] == '/' && s[1] == '/')
         while (*s && *s != '\n')
            *s++ = ' ';
      else
         s++;
   }
}

/* -m: the mapping macros' names, comma separated */
static const char *mapped;

/* the name of n bytes at p is one of the list's */
static int in_list(const char *list, const char *p, size_t n)
{
   while (*list)
   {
      const char *e = strchr(list, ',');
      size_t k = e ? (size_t)(e - list) : strlen(list);
      if (k == n && !strncmp(list, p, n))
         return 1;
      if (!e)
         break;
      list = e + 1;
   }
   return 0;
}

/* -m: the literal at p is an argument of NAME(...) or in NAME's #define */
static int is_mapped(const char *s, const char *p)
{
   const char *q = p, *a, *line;
   int depth = 0;
   /* back to the parenthesis it is inside */
   while (q > s)
   {
      char c = *--q;
      if (c == ';' || c == '{' || c == '}' || c == '#')
         break;
      if (c == ')')
         depth++;
      else if (c == '(' && depth)
         depth--;
      else if (c == '(')
      {
         a = q;
         while (a > s && (isalnum((unsigned char)a[-1]) || a[-1] == '_'))
            a--;
         if (a < q && in_list(mapped, a, (size_t)(q - a)))
            return 1;
         break;
      }
   }
   /* the logical line p is in: back over continued lines */
   line = p;
   for (;;)
   {
      while (line > s && line[-1] != '\n')
         line--;
      if (line - s >= 2 && line[-2] == '\\')
         line--;
      else
         break;
   }
   while (*line == ' ' || *line == '\t')
      line++;
   if (*line != '#')
      return 0;
   line++;
   while (*line == ' ' || *line == '\t')
      line++;
   if (strncmp(line, "define", 6))
      return 0;
   line += 6;
   while (*line == ' ' || *line == '\t')
      line++;
   for (a = line; isalnum((unsigned char)*a) || *a == '_'; a++)
      ;
   return in_list(mapped, line, (size_t)(a - line));
}

static int is_allowed(unsigned long v)
{
   unsigned i;
   for (i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++)
      if (allowed[i] == v)
         return 1;
   return 0;
}

/* the line of s that p is in, for the report */
static void report(const char *path, const char *s, const char *p,
      const char *what)
{
   const char *a = p, *b = p;
   unsigned line = 1;
   const char *q;

   for (q = s; q < p; q++)
      if (*q == '\n')
         line++;
   while (a > s && a[-1] != '\n')
      a--;
   while (*b && *b != '\n')
      b++;
   printf("FAIL: %s:%u: %s: %.*s\n", path, line, what, (int)(b - a), a);
}

static int scan(const char *path)
{
   char *s = read_all(path);
   const size_t n = strlen(path);
   const int asm = n > 2 && !strcmp(path + n - 2, ".S");
   const char *p;
   int bad = 0;

   if (!s)
   {
      printf("FAIL: cannot read %s\n", path);
      return 2;
   }
   strip_comments(s);
   for (p = s; !asm && (p = strstr(p, "ff_entry_")) != NULL; p++)
   {
      report(path, s, p, "an entry's words named by the code itself");
      bad = 1;
   }
   for (p = s; *p; p++)
   {
      unsigned long v;
      char *end;
      unsigned digits;

      if (p[0] != '0' || (p[1] != 'x' && p[1] != 'X')
            || (p > s && (isalnum((unsigned char)p[-1]) || p[-1] == '_')))
         continue;
      v      = strtoul(p + 2, &end, 16);
      digits = (unsigned)(end - (p + 2));
      if (digits == 8 && v >= 0x80010000UL && v <= 0x801FFFFFUL
            && !is_allowed(v) && !(mapped && is_mapped(s, p)))
      {
         report(path, s, p, mapped ? "a module address not mapped"
               : "a game address");
         bad = 1;
      }
      else if (digits == 4 && v >= 0x8001UL && v <= 0x801FUL && asm)
      {
         /* in the assembly, the high half of one (for lui) */
         report(path, s, p, "a game address's high half");
         bad = 1;
      }
      p = end - 1;
   }
   free(s);
   return bad;
}

int main(int argc, char **argv)
{
   int i = 1, r = 0;

   if (argc > 2 && !strcmp(argv[1], "-m"))
   {
      mapped = argv[2];
      i = 3;
   }
   if (argc <= i)
   {
      printf("usage: %s [-m NAME[,NAME...]] file...\n", argv[0]);
      return 2;
   }
   for (; i < argc; i++)
   {
      int k = scan(argv[i]);
      if (k > r)
         r = k;
   }
   printf("ff_addr: %s\n", r ? "FAILED" : "ok");
   return r;
}
