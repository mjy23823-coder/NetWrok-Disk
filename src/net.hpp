#pragma once

#include <winsock2.h>
#include <stdexcept>
#include <string>

namespace net
{
    constexpr int block_size = 4096;
    constexpr unsigned long max_size = 64 * 1024 * 1024; // 第一课限制为 64 MiB

    inline sockaddr_in address()
    {
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // 只允许本机连接
        addr.sin_port = htons(19090);
        return addr;
    }

    inline void check(int result, const char *operation)
    {
        if (result == SOCKET_ERROR)
        {
            const int code = WSAGetLastError();
            throw std::runtime_error(std::string(operation) + " failed: " + std::to_string(code));
        }
    }

    // 对象离开作用域时自动清理资源，发生异常时也一样。
    struct Winsock
    {
        Winsock()
        {
            WSADATA data{};
            if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
                throw std::runtime_error("WSAStartup failed");
        }
        ~Winsock() { WSACleanup(); }
        Winsock(const Winsock &) = delete;
        Winsock &operator=(const Winsock &) = delete;
    };

    struct Socket
    {
        SOCKET handle;
        explicit Socket(SOCKET value) : handle(value)
        {
            if (handle == INVALID_SOCKET)
                check(SOCKET_ERROR, "socket/accept");
        }
        ~Socket() { closesocket(handle); }
        Socket(const Socket &) = delete;
        Socket &operator=(const Socket &) = delete;
    };

    // 一次 send 可能只发出去一部分，继续发送剩余的字节。
    inline void send_all(SOCKET s, const char *data, int count)
    {
        while (count > 0)
        {
            const int sent = send(s, data, count, 0);
            check(sent, "send");
            if (sent == 0)
                throw std::runtime_error("No bytes sent");
            data += sent;
            count -= sent;
        }
    }

    // TCP 只传字节流。即使读 4 字节的文件长度，也可能需要多次 recv。
    inline void receive_exact(SOCKET s, char *data, int count)
    {
        while (count > 0)
        {
            const int received = recv(s, data, count, 0);
            check(received, "recv");
            if (received == 0)
                throw std::runtime_error("Connection closed too early");
            data += received;
            count -= received;
        }
    }
} // namespace net
