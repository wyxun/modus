---
description: 在主机上调试 BLM 模拟程序
---

旧版烧录和 RTT 流程已停用。进入 `example/blm` 后执行
`make sim HOST_OPT="-O0 -g"`，再用主机调试器运行
`build/at32f4/sim retry`。Windows 可执行文件带 `.exe` 后缀。
