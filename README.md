# MiniDrive · 第 1 课　把文件从客户端传给服务器

这节课只做一件事。把 `hello.txt` 交给客户端，让另一个进程通过 TCP 收到它，保存到 `storage` 目录，再向客户端确认保存成功。

## 先跑一次

在项目目录打开两个 PowerShell 终端。在终端 A 编译并启动服务器。

```powershell
Set-Location 'D:\c++\project'
.\build.cmd
.\build\Debug\server.exe
```

看到 `Listening on 127.0.0.1:19090` 后，保持这个窗口打开。服务器正在 `accept` 那一行等待连接。

在终端 B 上传文件。

```powershell
Set-Location 'D:\c++\project'
.\build\Debug\client.exe .\hello.txt
```

终端 A 会打印保存路径。第一次上传后，在终端 B 比较原件和副本的 SHA-256。

```powershell
Get-FileHash -Path .\hello.txt, .\storage\upload-1.bin
```

检查两行的 `Hash` 是否相同。再次上传会生成 `upload-2.bin`，依此类推。再次验证时用终端 A 显示的文件名。

用 Ctrl+C 停止服务器。改动代码后，先停止服务器再运行 `.\build.cmd`，避免 Windows 锁定正在运行的程序。

## 从哪里开始读

1. 打开 [client.cpp](src/client.cpp)，在 `wmain` 找到 `connect`。这里建立连接，接下来调用 `send_file`。
2. 对照 [server.cpp](src/server.cpp) 的 `receive_file`，看发送和接收的顺序怎样对应。
3. 最后读 [net.hpp](src/net.hpp) 的 `send_all` 和 `receive_exact`。先跳过初始化和资源清理代码。

| 顺序 | 客户端                 | 服务器                                   |
| ---- | ---------------------- | ---------------------------------------- |
| 1    | 用 `connect` 连接    | 用 `accept` 得到用于这次传输的套接字   |
| 2    | 发 4 字节文件长度      | 读满 4 字节，算出一共要收多少字节        |
| 3    | 反复从文件读一块并发送 | 反复接收一块并写入临时文件               |
| 4    | 等一个字节的回执       | 关闭文件，改成正式文件名，回复字符 `K` |

双方约定长度按网络字节序传输。客户端用 `htonl` 编码，服务器用 `ntohl` 解码。文件正文按原样发送，里面可以有零字节。

TCP 会按顺序交付字节。一次 `send` 写入的 4096 字节，接收方可能分好几次才读完。发送方也可能一次只发出一部分。因此读写函数要记录还剩多少字节，每次按实际收发量移动指针。

## 动手写第一段代码

在 `send_file` 的循环里找到 `remaining -= count;`。在下一行自己加一条 `std::cout` 语句，打印这轮发送的字节数和还剩多少字节。先在纸上推算 10000 字节的文件会输出几行。

重新编译并启动服务器，在终端 B 创建测试文件并上传。

```powershell
[System.IO.File]::WriteAllBytes("$PWD\build\practice.bin", [byte[]]::new(10000))
.\build\Debug\client.exe .\build\practice.bin
```

<details>
<summary>写完再展开核对</summary>

```cpp
std::cout << "sent " << count << ", remaining " << remaining << '\n';
```

| 轮次 | 本轮发送量 | 剩余量 |
| ---- | ---------: | -----: |
| 1    |       4096 |   5904 |
| 2    |       4096 |   1808 |
| 3    |       1808 |      0 |

试着解释最后一轮为什么只读取 1808 字节。再把测试文件大小改为 0，观察客户端是否仍能收到回执。

</details>

## 用 practice.exe 按文件名上传和下载

在项目根目录运行 `.\build\Debug\practice.exe list` 可以查看本机 `storage` 目录下的文件名和字节数。无需启动服务器，列表会跳过子目录和符号链接。

在项目根目录运行 `.\build.cmd` 后，打开两个 PowerShell 终端。每行先在 A 启动服务端，等出现 `Listening` 再执行 B 的命令。服务端每次处理一个请求就退出。如果 `storage\hello.txt` 已经存在，直接运行下载那一行。

| 操作 | 终端 A | 终端 B |
| --- | --- | --- |
| 上传 | `.\build\Debug\practice.exe upload-server` | `.\build\Debug\practice.exe upload-client .\hello.txt` |
| 下载 | `.\build\Debug\practice.exe download-server` | `.\build\Debug\practice.exe download-client hello.txt` |

上传时客户端传入本地路径，服务器保留文件名并写入 `storage`。下载时只传文件名，客户端保存到 `downloads`。两端都会拒绝覆盖同名文件。用下面的命令核对副本。

```powershell
Get-FileHash -Path .\storage\hello.txt, .\downloads\hello.txt
```

这套练习使用 Windows、Visual Studio 2022 和 C++20。服务器只监听本机，单文件上限为 64 MiB。尚未实现超时、登录或加密。
