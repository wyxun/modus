---
description: 单独构建 BLM 示例
---

在仓库根目录运行 `make -C example/blm arm CHIP=at32f4` 或
`make -C example/blm arm CHIP=stm32g4`。输出位于对应的
`example/blm/build/<chip>/`。默认配置禁止 Flash 擦写和应用跳转。
