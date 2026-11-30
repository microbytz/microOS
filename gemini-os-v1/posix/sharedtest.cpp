// libshared runtime test — exercises format, Datetime, RX, Lexer.
#include <stdio.h>
#include <format.h>
#include <Datetime.h>
#include <RX.h>
#include <Lexer.h>
#include <string>
#include <vector>

extern "C" int main() {
    // format
    std::string s = format("x={1} y={2}", 42, "ok");
    printf("format: %s\n", s.c_str());
    std::string f = format(3.14159, 6, 2);
    printf("format float: %s\n", f.c_str());
    printf("hex: %s\n", formatHex(255).c_str());
    printf("justify: '%s'\n", leftJustify("ab", 6).c_str());

    // Datetime — ISO parse + format
    Datetime dt("2024-06-15T10:30:00");
    printf("date: %04d-%02d-%02d %02d:%02d\n",
           dt.year(), dt.month(), dt.day(), dt.hour(), dt.minute());
    Datetime d2 = dt + (int64_t)7 * 86400;
    printf("date+7d: %04d-%02d-%02d\n", d2.year(), d2.month(), d2.day());

    // RX — match + captures
    RX rx("task\\d+");
    printf("rx 'task42'=%d 'foo'=%d\n",
           rx.match("task42"), rx.match("foo"));

    // Lexer
    Lexer lex("due.before and status:pending");
    std::string word;
    Lexer::Type type;
    int tokens = 0;
    while (lex.token(word, type)) tokens++;
    printf("lexer tokens: %d\n", tokens);

    // --- bug-fix regression checks ---
    // regex: group quantifier + alternation inside group
    RX rg("(ab)+");
    printf("grp (ab)+ 'abab'=%d 'abx'=%d\n", rg.match("abab"), rg.match("abx"));
    RX ra("(a|b)x");
    printf("alt (a|b)x 'ax'=%d 'bx'=%d 'abx'=%d\n",
           ra.match("ax"), ra.match("bx"), ra.match("abx"));
    // sregex_iterator positions via RX::match(starts, ends, in)
    RX ri("t[0-9]+");
    std::vector<int> starts, ends;
    ri.match(starts, ends, "x t12 y t345");
    printf("iter matches: %d start0=%d len1=%d\n",
           (int)starts.size(), starts[0], ends[1] - starts[1]);
    // setenv append path (heap migration)
    setenv("GEMINI_TEST", "works", 1);
    setenv("GEMINI_TEST2", "yes", 1);
    printf("setenv: %s %s PATH=%s\n",
           getenv("GEMINI_TEST"), getenv("GEMINI_TEST2"), getenv("PATH"));
    unsetenv("GEMINI_TEST");
    printf("unsetenv: %s\n", getenv("GEMINI_TEST") ? "leaked!" : "gone");

    puts("DONE");
    return 0;
}
