#include "net.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;

// 由服务端分配文件名，重复上传也会保留之前的文件。
fs::path next_path() {
    fs::create_directories("storage");
    for (int id = 1; ; ++id) {
        fs::path path = "storage/upload-" + std::to_string(id) + ".bin";
        if (!fs::exists(path)) return path;
    }
}

void receive_file(SOCKET connection) {
    unsigned long header{};
    net::receive_exact(connection, reinterpret_cast<char*>(&header), sizeof(header));
    const auto size = ntohl(header);
    if (size > net::max_size) throw std::runtime_error("File exceeds 64 MiB");

    const auto path = next_path();
    const auto temp = path.string() + ".part";
    try {
        std::ofstream file;
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.open(temp, std::ios::binary);

        char buffer[net::block_size];
        int remaining = static_cast<int>(size);
        while (remaining > 0) {
            const int count = std::min(remaining, net::block_size);
            net::receive_exact(connection, buffer, count);
            file.write(buffer, count);
            remaining -= count;
        }

        file.close();
        fs::rename(temp, path);
    } catch (...) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        throw;
    }
    std::cout << "Saved " << size << " bytes to " << path.string() << std::endl;
    net::send_all(connection, "K", 1);
}

int main() {
    try {
        net::Winsock runtime;
        net::Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
        const auto addr = net::address();
        net::check(bind(listener.handle, reinterpret_cast<const sockaddr*>(&addr),
                        sizeof(addr)), "bind");
        net::check(listen(listener.handle, SOMAXCONN), "listen");
        std::cout << "Listening on 127.0.0.1:19090" << std::endl;

        while (true) {
            net::Socket connection(accept(listener.handle, nullptr, nullptr));
            try {
                receive_file(connection.handle);
            } catch (const std::exception& error) {
                std::cerr << "Upload failed: " << error.what() << '\n';
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
