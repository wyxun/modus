# POSIX UART 回显

在 Linux 或 WSL 中，从仓库根目录运行。需要 GNU Make、GCC 或 Clang、
GNU ld 或 LLD。测试另外使用 Python 3 标准库。

```sh
make -C example/posix_uart test
```

[测试](tests/test_pty.py)在私有伪终端上运行，无需连接串口。
它检查控制台和串口是否分离，发送包含全部字节值的数据，检查暂停及恢复发送、
关闭控制台输入和两种退出路径。通过时输出
`PASS raw UART echo, local shell, shutdown and tty restoration`。

## 连接串口

```sh
make -C example/posix_uart
./example/posix_uart/build/demo /dev/ttyUSB0
```

把路径替换为单独的串口设备，控制台保持在本地终端。程序将串口设为
9600 波特、8N1、无流控。对端发送的字节会原样返回，包括空字节和换行符。
不指定设备时仅显示用法。

本地 MShell 支持 `help`、`ver`、`list`、`stats` 和 `quit`。`stats` 显示已写入串口的字节数
和启动以来的毫秒数。标准输入到达 EOF 后仍继续回显。`quit`、Ctrl+C、SIGTERM
或 SIGHUP 会让前台循环退出并恢复串口设置。

## 数据流

[构建配置](makefile)启用 `MODUS_HOST=1` 和 MShell，并通过
[主机链接脚本](../../tests/init_infos.ld)保留 `init_infos`。即使开启
`--gc-sections`，链接器也会保留 `Echo`、`stats` 和 `quit` 的注册记录。

- 前台 `poll` 等待串口和本地终端。串口每次最多读 128 字节，作为一条完整消息投给 `Echo`。这条消息只表示一次读取，应用协议需要自行处理分帧。
- `modus_Run()` 调用 `echo_Run()`。它检查 Ring，保留未写完的字节，直到发完才允许下一次读取。Ring 的 131 字节包括两字节长度和一个保留槽。
- `mtime` 使用主机单调时钟。示例无需周期中断。信号处理函数只设置退出标志，Ring 收发与 Shell 轮询都在前台执行。
