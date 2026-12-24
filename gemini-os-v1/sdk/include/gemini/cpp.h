#ifndef GEMINI_CPP_H
#define GEMINI_CPP_H
#ifndef __cplusplus
#error "gemini/cpp.h requires C++"
#endif
#include "gemini.h"

namespace gemini {
// Owns a descriptor. Moving transfers ownership; destruction closes it.
class Descriptor {
    int32_t fd_;
public:
    explicit Descriptor(int32_t fd = -1) : fd_(fd) {}
    ~Descriptor() { reset(); }
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    Descriptor(Descriptor&& other) : fd_(other.release()) {}
    Descriptor& operator=(Descriptor&& other) {
        if (this != &other) { reset(); fd_ = other.release(); }
        return *this;
    }
    int32_t get() const { return fd_; }
    bool valid() const { return fd_ >= 0; }
    int32_t release() { int32_t fd = fd_; fd_ = -1; return fd; }
    void reset() { if (fd_ >= 0) gk_close(fd_); fd_ = -1; }
};

class File : public Descriptor {
public:
    File() : Descriptor() {}
    File(const char* path, uint32_t flags) : Descriptor(gk_open(path, flags)) {}
    int32_t read(void* data, uint32_t size) { return gk_read(get(), data, size); }
    int32_t write(const void* data, uint32_t size) { return gk_write(get(), data, size); }
    int32_t seek(int32_t offset, uint32_t origin) { return gk_seek(get(), offset, origin); }
};

class Socket : public Descriptor {
public:
    explicit Socket(uint32_t type = GK_SOCK_STREAM) : Descriptor(gk_socket(type)) {}
    int32_t connect(const gk_sockaddr_in& address) { return gk_connect(get(), &address); }
    int32_t bind(const gk_sockaddr_in& address) { return gk_bind(get(), &address); }
    int32_t listen(uint32_t backlog) { return gk_listen(get(), backlog); }
    int32_t accept() { return gk_accept(get()); }
    int32_t send(const void* data, uint32_t size) { return gk_send(get(), data, size); }
    int32_t recv(void* data, uint32_t size) { return gk_recv(get(), data, size); }
    int32_t sendto(const void* data, uint32_t size, const gk_sockaddr_in& address) {
        return gk_sendto(get(), data, size, &address);
    }
    int32_t recvfrom(void* data, uint32_t size, gk_sockaddr_in* address = nullptr) {
        return gk_recvfrom(get(), data, size, address);
    }
    int32_t tls(const char* hostname) { return gk_tls_connect(get(), hostname); }
};
}
#endif
