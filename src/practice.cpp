#include "net.hpp"
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

struct FileInfo
{
    std::string fileName;
    std::uint64_t fileSize = 0;
};

// 练习 1：建立 TCP 连接。
void bind_address(SOCKET listener, const sockaddr_in &addr)
{
    int result = bind(listener, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr));
    net::check(result, "bind");
}

void start_listening(SOCKET listener)
{
    net::check(listen(listener, SOMAXCONN), "listen");
}

SOCKET wait_for_client(SOCKET listener)
{
    return accept(listener, nullptr, nullptr);
}

// 调用方保证 buf 至少能写入 size 个字节。
void receiveExact(SOCKET sock, char *buf, int size)
{
    if (size < 0)
        throw std::invalid_argument("Negative receive size");

    int total = 0;
    while (total < size)
    {
        // 前 total 个字节已经收到，从下一个空位开始写。
        const int n = recv(sock, buf + total, size - total, 0);
        net::check(n, "recv");
        if (n == 0)
            throw std::runtime_error("Connection closed before message was complete");
        total += n;
    }
}

constexpr std::uint32_t max_message_size = 1024 * 1024; // 1 MiB

void sendMessage(SOCKET sock, std::string_view message)
{
    if (message.size() > max_message_size)
    {
        throw std::length_error("Message exceeds 1 MiB");
    }

    // length 用于本地计数，header 的 4 个字节用于网络传输。
    const auto length = static_cast<std::uint32_t>(message.size());
    const std::uint32_t header = htonl(length);
    net::send_all(sock, reinterpret_cast<const char *>(&header), sizeof(header));

    // 头部和正文分别存放，正文从第一个字节开始发。
    net::send_all(sock, message.data(), static_cast<int>(length));
}

std::string receiveMessage(SOCKET sock)
{
    // 第一次读：先准备一个 4 字节的变量，让 receiveExact 把消息头写进去。
    std::uint32_t header = 0;
    receiveExact(sock, reinterpret_cast<char *>(&header), sizeof(header));

    // 把网络字节序转为本机的长度，检查后再分配空间。
    const std::uint32_t length = ntohl(header);
    if (length > max_message_size)
    {
        throw std::length_error("Message exceeds 1 MiB");
    }

    // 第二次读：把正文直接写进字符串。长度为 0 时 receiveExact 会直接返回。
    std::string message(length, '\0');
    receiveExact(sock, message.data(), static_cast<int>(length));
    return message;
}

bool sendFileInfo(SOCKET sock, const fs::path &path)
{
    // 1. 判断文件是否存在
    if (!fs::exists(path))
    {
        std::cerr << "文件不存在" << std::endl;
        return false;
    }
    // 2. 判断是否为普通文件
    if (!fs::is_regular_file(path))
    {
        std::cerr << "请选择普通文件" << std::endl;
        return false;
    }

    // 3. 获取文件名
    const std::string fileName = path.filename().string();
    // 4. 获取文件大小
    const auto fileSize = fs::file_size(path);
    // 5. 发送 UPLOAD 指令
    sendMessage(sock, "UPLOAD");
    // 6. 发送文件名
    sendMessage(sock, fileName);
    // 7. 发送文件大小
    sendMessage(sock, std::to_string(fileSize));
    // 8. 返回成功
    return true;
}

// 上传和下载共用同一个文件大小上限。
bool parseFileSize(const std::string &sizeText, std::uint64_t &fileSize)
{
    if (sizeText.empty() || sizeText.find_first_not_of("0123456789") != std::string::npos)
        return false;
    try
    {
        fileSize = std::stoull(sizeText);
    }
    catch (const std::out_of_range &)
    {
        return false;
    }
    return fileSize <= net::max_size;
}

bool receiveFileInfo(SOCKET sock, FileInfo &info)
{
    // 1. 对应 sendMessage(sock, "UPLOAD")。
    const std::string command = receiveMessage(sock);
    if (command != "UPLOAD")
        return false;

    // 2. 对应 sendMessage(sock, fileName)，例如 "hello.txt"。
    const std::string fileName = receiveMessage(sock);
    // 3. 对应 sendMessage(sock, std::to_string(fileSize))，例如 "18"。
    const std::string sizeText = receiveMessage(sock);

    std::uint64_t fileSize;
    if (fileName.empty() || !parseFileSize(sizeText, fileSize))
        return false;

    // info 是引用，调用者的 FileInfo 会保留这两个值。
    info.fileName = fileName;
    info.fileSize = fileSize;
    return true;
}

bool sendFileData(SOCKET sock, const fs::path &path)
{
    std::ifstream input(path, std::ios::binary);

    if (!input)
    {
        return false;
    }

    char buffer[4096];

    while (input)
    {
        input.read(buffer, sizeof(buffer));

        auto count = input.gcount();

        if (count == 0)
            break;

        net::send_all(sock, buffer, static_cast<int>(count));
    }

    return input.eof() && !input.bad();
}

// 按声明的字节数接收，收满就结束。
bool recvFileData(SOCKET sock, std::ofstream &output, std::uint64_t fileSize)
{
    char buffer[net::block_size];
    int remaining = static_cast<int>(fileSize);
    while (remaining > 0)
    {
        const int count = std::min(remaining, net::block_size);
        receiveExact(sock, buffer, count);
        output.write(buffer, count);
        if (!output)
            return false;
        remaining -= count;
    }
    return true;
}

// 只接受单个文件名，客户端不能指定服务端的目录或驱动器。
bool validFileName(const std::string &name)
{
    return !name.empty() && name.size() <= 255 &&
           name.back() != '.' && name.back() != ' ' &&
           name.find_first_of("\\/:*?\"<>|") == std::string::npos &&
           std::none_of(name.begin(), name.end(), [](unsigned char c)
                        { return c < 32; });
}

// 上传时服务器保存到 storage，下载时客户端保存到 downloads。
void saveReceivedFile(SOCKET sock, const FileInfo &info, const fs::path &folder)
{
    if (!validFileName(info.fileName))
    {
        sendMessage(sock, "INVALID");
        throw std::runtime_error("Invalid file name");
    }

    fs::create_directories(folder);
    const fs::path target = folder / info.fileName;
    if (fs::exists(target))
    {
        sendMessage(sock, "EXISTS");
        throw std::runtime_error("File already exists");
    }

    // 写入独立的临时文件，完整接收后再改名，避免覆盖已有文件。
    wchar_t temp[MAX_PATH];
    if (!GetTempFileNameW(folder.c_str(), L"mdu", 0, temp))
        throw std::runtime_error("Cannot create temporary file");
    try
    {
        std::ofstream output(fs::path(temp), std::ios::binary);
        if (!output)
            throw std::runtime_error("Cannot open temporary file");

        sendMessage(sock, "READY");
        if (!recvFileData(sock, output, info.fileSize))
            throw std::runtime_error("Write failed");
        output.close();
        if (!output || !MoveFileW(temp, target.c_str()))
            throw std::runtime_error("Cannot finish saving file");
    }
    catch (...)
    {
        DeleteFileW(temp);
        throw;
    }
    sendMessage(sock, "SUCCESS");
    std::cout << "Saved " << target.string() << std::endl;
}

bool sendDownloadRequest(SOCKET sock, const std::string &fileName)
{
    if (fileName.empty())
    {
        std::cerr << "文件名不能为空" << std::endl;
        return false;
    }
    sendMessage(sock, "DOWNLOAD");
    sendMessage(sock, fileName);
    return true;
}

void listFiles()
{
    const fs::path folder = "storage";
    if (!fs::exists(folder))
    {
        std::cout << "No files in storage.\n";
        return;
    }

    // 只列出当前目录的普通文件，跳过子目录和符号链接。
    bool found = false;
    for (const auto &entry : fs::directory_iterator(folder))
    {
        if (entry.is_symlink() || !entry.is_regular_file())
            continue;

        const auto fileName = entry.path().filename().string();
        const auto fileSize = entry.file_size();
        std::cout << fileName << " (" << fileSize << " bytes)\n";
        found = true;
    }

    if (!found)
        std::cout << "No files in storage.\n";
}

void handleDownload(SOCKET sock)
{
    const std::string command = receiveMessage(sock);
    if (command != "DOWNLOAD")
    {
        sendMessage(sock, "INVALID");
        return;
    }
    const std::string fileName = receiveMessage(sock);
    if (!validFileName(fileName))
    {
        sendMessage(sock, "INVALID");
        return;
    }

    const fs::path path = fs::path("storage") / fileName;
    // 只读取 storage 中的普通文件，不跟随链接。
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT) || !fs::is_regular_file(path))
    {
        sendMessage(sock, "NOT_FOUND");
        return;
    }
    const auto fileSize = fs::file_size(path);
    if (fileSize > net::max_size)
    {
        sendMessage(sock, "TOO_LARGE");
        return;
    }

    sendMessage(sock, "OK");
    sendMessage(sock, std::to_string(fileSize));
    if (receiveMessage(sock) != "READY")
        return;
    if (!sendFileData(sock, path))
        throw std::runtime_error("Cannot read file");
    if (receiveMessage(sock) != "SUCCESS")
        throw std::runtime_error("Download not confirmed");
    std::cout << "Sent " << fileName << " (" << fileSize << " bytes)\n";
}

void downloadFile(SOCKET sock, const std::string &fileName)
{
    if (!sendDownloadRequest(sock, fileName))
        throw std::runtime_error("Cannot send download request");

    const std::string status = receiveMessage(sock);
    if (status != "OK")
        throw std::runtime_error("Download rejected: " + status);

    FileInfo info;
    info.fileName = fileName;
    if (!parseFileSize(receiveMessage(sock), info.fileSize))
        throw std::runtime_error("Invalid download size");
    saveReceivedFile(sock, info, "downloads");
}

enum class FileMode
{
    Info,
    Upload,
    Download
};

void run_file_server(const sockaddr_in &addr, FileMode mode)
{
    net::Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    bind_address(listener.handle, addr);
    start_listening(listener.handle);
    std::cout << "Listening on 127.0.0.1:" << ntohs(addr.sin_port) << std::endl;
    net::Socket connection(wait_for_client(listener.handle));

    if (mode == FileMode::Download)
    {
        handleDownload(connection.handle);
        return;
    }

    FileInfo info;
    if (!receiveFileInfo(connection.handle, info))
    {
        sendMessage(connection.handle, "INVALID");
        throw std::runtime_error("Invalid file information");
    }
    std::cout << "File: " << info.fileName << "\nSize: " << info.fileSize << " bytes\n";
    if (mode == FileMode::Upload)
        saveReceivedFile(connection.handle, info, "storage");
    else
        sendMessage(connection.handle, "READY");
}

void run_file_client(const sockaddr_in &addr, const fs::path &path, FileMode mode)
{
    net::Socket connection(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    net::check(connect(connection.handle, reinterpret_cast<const sockaddr *>(&addr),
                       sizeof(addr)),
               "connect");
    if (mode == FileMode::Download)
    {
        downloadFile(connection.handle, path.string());
        return;
    }
    if (!sendFileInfo(connection.handle, path))
        throw std::runtime_error("Cannot send file information");

    const std::string reply = receiveMessage(connection.handle);
    if (reply != "READY")
        throw std::runtime_error("File information rejected: " + reply);
    std::cout << "Server: " << reply << std::endl;

    if (mode == FileMode::Upload)
    {
        if (!sendFileData(connection.handle, path))
            throw std::runtime_error("Cannot read file");
        const std::string result = receiveMessage(connection.handle);
        if (result != "SUCCESS")
            throw std::runtime_error("Upload failed: " + result);
        std::cout << "Server: " << result << std::endl;
    }
}

// 原来的双客户端阻塞实验，端口 19091。
void run_server(const sockaddr_in &addr)
{
    net::Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    bind_address(listener.handle, addr);
    start_listening(listener.handle);
    std::cout << "Listening on 127.0.0.1:19091" << std::endl;

    for (int id = 1; id <= 2; ++id)
    {
        std::cout << "Waiting for client " << id << std::endl;
        net::Socket connection(wait_for_client(listener.handle));
        std::cout << "Accepted client " << id << std::endl;
        if (id == 1)
        {
            // 用等待回车模拟耗时的上传，让你有时间启动第二个客户端。
            std::cout << "Start client 2, then press Enter here." << std::endl;
            std::cin.get();
        }
        net::send_all(connection.handle, "OK", 2);
    }
}

void run_client(const sockaddr_in &addr)
{
    net::Socket connection(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    net::check(connect(connection.handle, reinterpret_cast<const sockaddr *>(&addr),
                       sizeof(addr)),
               "connect");
    std::cout << "Connected. Waiting for reply..." << std::endl;
    char reply[2];
    receiveExact(connection.handle, reply, 2);
    std::cout << "Reply: " << std::string_view(reply, 2) << std::endl;
}

// 每条消息只有长度字段固定为 4 字节，指令和回复可以有不同长度。
constexpr std::string_view commands[] = {"PING", "HELP", "TIME", "HELLO"};

std::string_view reply_for(std::string_view command)
{
    if (command == "PING")
        return "PONG";
    if (command == "HELP")
        return "LIST";
    if (command == "TIME")
        return "2026";
    if (command == "HELLO")
        return "Hello, MiniDrive!";
    return "ERR!";
}

void run_command_server(const sockaddr_in &addr)
{
    net::Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    bind_address(listener.handle, addr);
    start_listening(listener.handle);
    std::cout << "Listening on 127.0.0.1:19092" << std::endl;
    net::Socket connection(wait_for_client(listener.handle));

    for (size_t i = 0; i < std::size(commands); ++i)
    {
        const std::string command = receiveMessage(connection.handle);
        const auto reply = reply_for(command);
        sendMessage(connection.handle, reply);
        std::cout << command << " -> " << reply << std::endl;
    }
}

void run_command_client(const sockaddr_in &addr)
{
    net::Socket connection(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    net::check(connect(connection.handle, reinterpret_cast<const sockaddr *>(&addr),
                       sizeof(addr)),
               "connect");

    for (auto command : commands)
    {
        sendMessage(connection.handle, command);
        const std::string reply = receiveMessage(connection.handle);
        std::cout << command << " -> " << reply << std::endl;
    }
}

int main(int argc, char *argv[])
{
    try
    {
        if (argc == 2 && std::string_view(argv[1]) == "list")
        {
            listFiles();
            return 0;
        }

        net::Winsock runtime;
        auto addr = net::address();
        addr.sin_port = htons(19091);
        if (argc == 1)
        {
            run_server(addr);
        }
        else if (argc == 2 && std::string_view(argv[1]) == "client")
        {
            run_client(addr);
        }
        else if (argc == 2 && std::string_view(argv[1]) == "ping-server")
        {
            addr.sin_port = htons(19092);
            run_command_server(addr);
        }
        else if (argc == 2 && std::string_view(argv[1]) == "ping-client")
        {
            addr.sin_port = htons(19092);
            run_command_client(addr);
        }
        else if (argc == 2 && std::string_view(argv[1]) == "info-server")
        {
            addr.sin_port = htons(19093);
            run_file_server(addr, FileMode::Info);
        }
        else if (argc == 3 && std::string_view(argv[1]) == "info-client")
        {
            addr.sin_port = htons(19093);
            run_file_client(addr, argv[2], FileMode::Info);
        }
        else if (argc == 2 && std::string_view(argv[1]) == "upload-server")
        {
            addr.sin_port = htons(19094);
            run_file_server(addr, FileMode::Upload);
        }
        else if (argc == 3 && std::string_view(argv[1]) == "upload-client")
        {
            addr.sin_port = htons(19094);
            run_file_client(addr, argv[2], FileMode::Upload);
        }
        else if (argc == 2 && std::string_view(argv[1]) == "download-server")
        {
            addr.sin_port = htons(19095);
            run_file_server(addr, FileMode::Download);
        }
        else if (argc == 3 && std::string_view(argv[1]) == "download-client")
        {
            addr.sin_port = htons(19095);
            run_file_client(addr, argv[2], FileMode::Download);
        }
        else
        {
            std::cerr << "Usage: practice.exe [list|client|ping-server|ping-client|info-server|info-client <file>"
                         "|upload-server|upload-client <file>|download-server|download-client <name>]\n";
            return 1;
        }
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
