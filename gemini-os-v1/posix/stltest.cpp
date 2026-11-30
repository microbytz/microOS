// Mini-STL smoke test: string, vector, map, algorithm.
#include "stdio.h"
#include <string>
#include <vector>
#include <map>
#include <algorithm>

extern "C" int main(void) {
    std::string a = "hello";
    std::string b = a + " world";               // operator+
    a += "!";
    printf("str: '%s' len=%u find(world)=%u\n",
           b.c_str(), b.size(), b.find("world"));
    printf("substr: '%s' eq=%d\n",
           b.substr(6, 5).c_str(), (a == "hello!"));

    std::vector<int> v;
    for (int i = 1; i <= 5; i++) v.push_back(i * i);
    int sum = 0;
    for (int* it = v.begin(); it != v.end(); ++it) sum += *it;
    printf("vec size=%u sum=%d\n", v.size(), sum);
    std::sort(v.begin(), v.end());
    printf("vec sorted first=%d last=%d\n", v[0], v.back());

    std::vector<std::string> sv;                 // vector of non-POD
    sv.push_back("delta"); sv.push_back("alpha"); sv.push_back("charlie");
    std::sort(sv.begin(), sv.end());
    printf("sv sorted: %s %s %s\n", sv[0].c_str(), sv[1].c_str(), sv[2].c_str());

    std::map<std::string, int> m;
    m["one"] = 1; m["two"] = 2; m["one"] = 11;   // overwrite via operator[]
    printf("map: one=%d two=%d size=%u found=%d\n",
           m["one"], m["two"], m.size(), m.count("two"));

    printf("DONE\n");
    return 0;
}
