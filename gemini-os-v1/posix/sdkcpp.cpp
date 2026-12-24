#include <gemini/cpp.h>

int main() {
    gemini::File file("/APPDATA/CPPDEMO.TXT", GK_OPEN_WRITE | GK_OPEN_CREATE | GK_OPEN_TRUNC);
    if (!file.valid()) return 1;
    const char text[] = "Gemini C++ SDK\n";
    if (file.write(text, sizeof(text) - 1) != (int32_t)(sizeof(text) - 1)) return 1;
    gemini::Socket socket;
    return socket.valid() ? 0 : 1;
}
