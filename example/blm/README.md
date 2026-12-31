# BLM 串口引导示例

BLM 用一个 Modus V0.7 对象接收单个 Ymodem 文件。主机和两种 Cortex-M4
构建配置共用同一份接收逻辑。默认运行内存模拟，不接触串口、调试器或真实 Flash。

**板级代码仅做交叉编译和离线检查，尚未在实机上验收。** 默认
`BLM_ENABLE_BOARD_UPDATE=0`。硬件端口会拒绝解锁、擦除、写入和应用跳转。
Makefile 不提供烧录、复位或 RTT 命令。

## 主机验证

在仓库根目录运行。需要 GNU Make、GCC 和 GNU ld。Windows 可用 MinGW 的
`mingw32-make` 代替 `make`。

```sh
make -C example/blm test
make -C example/blm test CHIP=stm32g4
make -C example/blm case-retry
```

不带参数的 `make -C example/blm` 也会运行第一组测试。每个用例启动独立进程，
通过 `init_infos` 注册接收对象，进入真实的 `modus_Run()` 调度循环。
[主机入口](tests/sim.c) 注入 1 MHz 单调计数、内存 UART 和应用区字节数组。
模拟跳转只记录次数。看到每个用例输出 `BLM <名称> OK` 并退出 0 即通过。

- `boot`、`button`、`full` 检查已有应用、按键强制升级和占满整个应用区的传输。
- `retry` 检查帧跨时限、缺少 CRC 末字节、包号与反码、丢失确认和重发。
  `full` 还检查序号 255、0、1 前后的重复包。
- 其余用例覆盖计时回绕、超时退出、非法向量、超长文件、取消、提前结束、
  错误尾包、Flash 失败、回读不一致和跳转前向量变化。

## ARM 构建检查

需要带 C 运行库的 LLVM Embedded Toolchain for Arm、`llvm-objcopy`、
`llvm-size`、`llvm-nm` 和 Python 3。工具链加入 PATH，或设置带尾部斜线的
`LLVM_PATH`。以下命令只生成并检查构建产物。

```sh
make -C example/blm arm-check
make -C example/blm arm-check ARM_OPT="-Oz -flto"
make -C example/blm arm CHIP=at32f4
make -C example/blm arm CHIP=stm32g4
```

`arm` 与 `release` 都输出 `example/blm/build/<chip>/blm.elf`、`blm.map` 和
`blm.bin`。`arm-check` 对两种配置执行 [镜像检查](tests/check_arm.py)，
验证初始栈、复位与 SysTick 向量、Modus 注册记录及 16 KiB 的镜像体积目标。
链接脚本仍为引导程序预留 64 KiB。样例构建通过不能证明硬件时序或 Flash 操作正确。

## 内存布局与板级约定

下列地址区间均为左闭右开。引导区为 `[0x08000000, 0x08010000)`。
原有 2 KiB 保留页 `[0x08010000, 0x08010800)` 继续保留，不读写版本或升级标志。
现有应用起点保持为 `0x08010800`。

| 构建配置 | 应用上限（不含） | 可用大小 | 栈顶上限 | 时钟与串口配置 |
| --- | --- | --- | --- | --- |
| `at32f4` | `0x08080000` | 446 KiB | `0x20018000` | 8 MHz 外部晶振，目标 120 MHz，USART1 PA9/PA10 |
| `stm32g4` | `0x08020000` | 62 KiB | `0x20004000` | 复位后使用 HSI16，USART2 PA2/PA3 |

- `at32f4` 按 AT32F407VGT7 建模。1 MiB Flash 分为两个各 512 KiB 的 bank，
  端口只操作第一个 bank。第二个 bank 使用另一组寄存器。
  参见 [AT32F403A/407 参考手册第 2.2、5.7 节](https://www.arterychip.com/download/RM/RM_AT32F403A_407_EN_V2.06.pdf)。
- `stm32g4` 按具有 128 KiB Flash 的 STM32G431xB 建模，栈检查仅接受
  前 16 KiB SRAM1。不同容量型号不可直接沿用。
  参见 [STM32G431 数据手册](https://www.st.com/resource/en/datasheet/stm32g431cb.pdf)
  和 [RM0440](https://www.st.com/resource/en/reference_manual/rm0440-stm32g4-series-advanced-armbased-32bit-mcus-stmicroelectronics.pdf)。
- 两种配置均为 115200、8N1，PA0 低电平请求升级。端口按预设引脚编译，
  不自动探测芯片容量、选项字节或板上连线。配置见 [userconfig.h](userconfig.h)。

## 阅读顺序

1. [板级启动](port/blm_board.c) 先确定 HCLK，配置每毫秒一次的 SysTick，
   再检查 `mtime_Init`。[主入口](main.c) 在 SysTick 首行调用
   `mtime_OnSysTick`，前台通过 `mtime_IsExpired` 控制 LED。
2. [接收对象](core/blm.c) 内嵌 `modus_base_t`、`mpt_t` 和帧缓冲区。
   `blm_Init` 先检查注册资格，最后调用 `mbase_Init`。应用在 `modus_Init`
   成功后调用一次 `blm_Start`。终态保持到复位。示例只绑定一条 UART 和一个应用区。
3. [协议解析](core/blm_protocol.c) 通过 [静态 MDI 流](port/mdi_hw.h)
   非阻塞读取。只支持 128 字节 SOH 和 CRC-16/XMODEM，不接受 1 KiB STX、
   单字节校验和或多文件批次。每帧先等待控制字节，再给帧体 1 秒时间。
   空闲等候首包时继续请求 `C`。传输中连续 10 次超时或坏帧会终止会话。
4. 首包须含文件名和十进制大小。首个数据包的栈顶和复位向量有效后才擦除。
   每次操作后重新上锁，写入后回读。数据长度必须与声明相符。只有 CRC、
   前一包序号和完整载荷均匹配的重传才补发确认，避免再次擦写。
5. 接收完两次 EOT 和全零的 0 号尾包才写入最前面的 8 字节向量。
   延时 100 ms 后再次比较向量，再交给端口处理跳转。

## 使用边界

这是单应用区示例。帧 CRC、回读和向量范围检查无法验证固件来源，示例没有
签名验证、防回滚或断电恢复机制。冷启动仅能检查应用区内的向量。
两个构建配置都把中断向量、SysTick 处理函数和 Flash 等待代码放在 Flash 中。
同一 bank 的擦写可能阻塞取指。若错过 1 ms 的记账窗口，时间戳和基于它的
软件超时可能失准，详见[时间一致性约定](../../docs/v0.7/architecture.md)。

板级项目须自行核对存储布局、时钟、写保护、擦写期间的取指与中断、缓存、
掉电处理和应用交接，再决定是否显式启用 `BLM_ENABLE_BOARD_UPDATE`。
跳转时中断保持屏蔽，应用须重新配置外设并恢复中断。旧的 RTT 读取工具和
[历史时序记录](docs/walkthrough_timing_stabilization.md) 不参与当前构建。
