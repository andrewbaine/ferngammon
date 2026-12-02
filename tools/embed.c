/* Writes a file to stdout as a C array, so that the binary can carry it
 * without a long string literal, which -Wpedantic refuses past 4095 bytes:
 *
 *   embed <name> < file > file.h
 *
 * declares static const char <name>[] and size_t <name>_LEN. */
#include <stdio.h>

int main(int argc, char **argv) {
    if (argc != 2) {
        fputs("usage: embed <name> < file > file.h\n", stderr);
        return 2;
    }
    printf("static const char %s[] = {", argv[1]);
    long n = 0;
    int c;
    while ((c = getchar()) != EOF)
        /* As a signed char's value, since plain char is signed on x86: a
         * byte of UTF-8 past 127 would otherwise overflow it. */
        printf("%s%d,", n++ % 16 == 0 ? "\n    " : "",
               c > 127 ? c - 256 : c);
    if (ferror(stdin))
        return 1;
    printf("\n    0};\nenum { %s_LEN = %ld };\n", argv[1], n);
    return fflush(stdout) != 0;
}
