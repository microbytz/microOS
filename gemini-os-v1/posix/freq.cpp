// freq — word-frequency counter: a real utility built on mini-STL.
// Usage: freq FILE  → top-8 most common words
#include "stdio.h"
#include "stdlib.h"
#include "ctype.h"
#include <string>
#include <vector>
#include <map>
#include <algorithm>

static bool by_count(const std::pair<std::string,int>& a,
                     const std::pair<std::string,int>& b) {
    return a.second > b.second;   // descending
}

extern "C" int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: freq FILE\n"); return 1; }
    int fd = open(argv[1], 0 /*O_RDONLY*/);
    if (fd < 0) { printf("freq: cannot open %s\n", argv[1]); return 1; }

    std::map<std::string, int> counts;
    std::string w;
    char buf[256];
    int n;
    while ((n = read(fd, buf, sizeof(buf))) > 0) {
        for (int i = 0; i < n; i++) {
            char c = buf[i];
            if (isalnum(c)) w.push_back((char)tolower(c));
            else if (!w.empty()) { counts[w]++; w.clear(); }
        }
    }
    if (!w.empty()) counts[w]++;
    close(fd);

    std::vector<std::pair<std::string,int> > items;
    for (auto it = counts.begin(); it != counts.end(); ++it)
        items.push_back(*it);
    std::sort(items.begin(), items.end(), by_count);

    printf("%u unique words in %s\n", items.size(), argv[1]);
    unsigned show = items.size() < 8 ? items.size() : 8;
    for (unsigned i = 0; i < show; i++)
        printf("  %3u  %s\n", items[i].second, items[i].first.c_str());
    printf("DONE\n");
    return 0;
}
