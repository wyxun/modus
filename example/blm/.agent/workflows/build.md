---
description: 编译并检查两个 BLM Cortex-M4 构建配置
---

在仓库根目录运行 `make -C example/blm arm-check`，核对两个目标的
镜像体积、复位向量、SysTick 向量和初始化记录。仅执行编译和离线检查。
