#include "net.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>

void send_file(SOCKET connection, const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot open input file");
    const auto size = std::filesystem::file_size(path);
    if (size > net::max_size) throw std::runtime_error("File exceeds 64 MiB");

    // 第一步：先发 4 字节长度，接收方就知道该等多少字节。
    const auto header = htonl(static_cast<unsigned long>(size));
    net::send_all(connection, reinterpret_cast<const char*>(&header), sizeof(header));

    // 第二步：读一块，发一块。最后一块可能装不满。
    char buffer[net::block_size];
    int remaining = static_cast<int>(size);
    while (remaining > 0) {
        const int count = std::min(remaining, net::block_size);
        if (!file.read(buffer, count)) throw std::runtime_error("File read failed");
        net::send_all(connection, buffer, count);
        remaining -= count;
        std::cout<<"本次发送字节数："<<count<<"剩余"<<remaining<<"字节"<<std::endl;
    }

    // 第三步：等服务器确认文件已经保存。
    char reply{};
    net::receive_exact(connection, &reply, 1);
    if (reply != 'K') throw std::runtime_error("Upload failed");
    std::cout << "Uploaded " << size << " bytes\n";
}

int wmain(int argc, wchar_t* argv[]) {
    if (argc != 2) {
        std::cerr << "Usage: client.exe <file>\n";
        return 1;
    }
    try {
        net::Winsock runtime;
        net::Socket connection(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
        const auto addr = net::address();
        net::check(connect(connection.handle, reinterpret_cast<const sockaddr*>(&addr),
                           sizeof(addr)), "connect");
        send_file(connection.handle, argv[1]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
