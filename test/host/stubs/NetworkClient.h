#pragma once
#include <sys/socket.h>
#include <unistd.h>
#include <errno.h>
#include <stdint.h>

// Minimal non-owning socket adapter for testing the production WebClient.
class NetworkClient {
    int descriptor_;
public:
    explicit NetworkClient(int descriptor = -1) : descriptor_(descriptor) {}
    virtual ~NetworkClient() = default;
    int fd() const { return descriptor_; }
    int available() const {
        char c;
        return recv(fd(), &c, 1, MSG_PEEK | MSG_DONTWAIT);
    }
    bool connected() const {
        int n = available();
        return n > 0 || (n < 0 && errno == EAGAIN);
    }
    void stop() { if (fd() >= 0) close(descriptor_); descriptor_ = -1; }
    int read(uint8_t* data, size_t size) { return recv(fd(), data, size, MSG_DONTWAIT); }
    virtual size_t readBytes(char*, size_t) { return 0; }
    virtual size_t write(const uint8_t*, size_t) { return 0; }
};
