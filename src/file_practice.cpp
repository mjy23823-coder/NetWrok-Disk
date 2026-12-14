#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

bool copyFile(const std::string &src, const std::string &des)
{
    // 读取的源文件
    std::ifstream input(src, std::ios::binary);
    if (!input)
    {
        std::cerr << "Cannot open " << src << "\n";
        return 0;
    }

    // 打开输出文件会清空原内容，先检查两个路径是否指向同一文件。
    std::error_code ec;
    if (std::filesystem::equivalent(src, des, ec))
    {
        std::cerr << "Source and destination are the same file\n";
        return false;
    }

    // 写入的目标文件
    std::ofstream output(des, std::ios::binary);
    if (!output)
    {
        std::cerr << "Cannot open " << des << "\n";
        return false;
    }
    // 创建一个4096字节的缓冲区
    char buffer[4096];

    while (input)
    {
        input.read(buffer, sizeof(buffer));
        const auto count = input.gcount();
        if (count == 0)
            break;

        output.write(buffer, count); // 只写本轮实际读到的字节
        if (!output)
        {
            std::cerr << "Write failed\n";
            return false;
        }
        std::cout << "Copied " << count << " bytes\n";
    }
    if (input.bad() || !input.eof())
    {
        std::cerr << "Read failed\n";
        return false;
    }
    output.close();
    if (!output)
    {
        std::cerr << "Could not finish writing the copy\n";
        return false;
    }
    return true;
}

int main()
{
    // 在项目根目录运行。每次运行都会重写 build 中的练习副本。
    if (!copyFile("hello.txt", "build/hello-copy.txt"))
        return 1;

    std::cout << "Saved build/hello-copy.txt\n";
    return 0;
}
