---
description: 在主机内存中验证 BLM 的传输和错误处理
---

在仓库根目录运行 `make -C example/blm test` 和
`make -C example/blm test CHIP=stm32g4`。这两个命令使用模拟 UART、
模拟 Flash 和注入的单调时钟，不访问硬件。
