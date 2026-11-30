// STREAMTEST — exercises iostream/sstream + the new libc funcs.
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

extern "C" int main() {
    std::cout << "cout works: int=" << 42 << " str=ok" << std::endl;
    std::cerr << "cerr works too" << std::endl;

    std::ostringstream oss;
    oss << "built " << 7 << " chars: '" << "xyz" << "' d=" << 3.5;
    std::string s = oss.str();
    std::cout << "sstream: " << s << std::endl;

    std::istringstream iss("12 34 56");
    int a, b, c;
    iss >> a >> b >> c;
    std::cout << "parsed: " << a << "," << b << "," << c << std::endl;

    std::stringstream ss("alpha beta");
    std::string w1, w2;
    ss >> w1 >> w2;
    std::cout << "ss words: " << w1 << " " << w2 << std::endl;

    std::cout << "strtof(2.5)=" << strtof("2.5", 0)
              << " strtod(-1.25e2)=" << strtod("-1.25e2", 0) << std::endl;

    const char* path = getenv("PATH");
    std::cout << "getenv PATH=" << (path ? path : "(unset)") << std::endl;

    time_t t = time(0);
    struct tm* tmv = localtime(&t);
    char buf[64];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", tmv);
    std::cout << "localtime: " << buf << " yday=" << tmv->tm_yday << std::endl;

    std::cout << "DONE" << std::endl;
    return 0;
}
