# 双实例传感器模板

`SensorA` 和 `SensorB` 使用同一个 Class 和 Driver，在同一前台循环中分别按
10 µs 和 6 µs 周期采样。主机程序用模拟端口与可控时钟运行一次自检并退出。

## 运行

在仓库根目录执行以下命令。需要 GNU Make、GCC 和 GNU ld。
Windows 下如果 GNU Make 名为 `mingw32-make`，用它替换 `make` 即可。

```sh
make -C example/template test
```

这条命令运行双实例和异步校准两个程序。只看双实例可运行
`make -C example/template run`。两项自检都成功时输出

```text
PASS SensorA + SensorB: ring, sampling, restart, reset
PASS calibration: start, cancel, timeout, driver fault
```

失败时会打印断言所在的行号和条件，并返回非零状态。
单独运行 `make -C example/template` 可生成 `build/template_demo`，
Windows 下文件名带 `.exe` 后缀。用 `make -C example/template clean`
清理当前平台的产物。

主机构建通过 [init_infos.ld](../../tests/init_infos.ld) 保留注册记录，
避免链接器清理未引用的段时移除实例。移植到单片机时，应在固件链接
脚本中按目标内存布局保留同一张表。

## 双实例示例

1. [main.c](main.c) 用 `MODUS_DECLARE_OBJECT` 分配两个实例。每个实例
   有唯一 ID、独占模拟端口和采样周期。先检查 `mtime_Init` 与
   `modus_Init` 的结果，再投递事件和消息，调用 `modus_Run`。
2. [template_class.c](template_class.c) 先检查 ID 和对象地址，再初始化
   Driver，最后注册。只读接口表可共享。每个实例独占 Base、消息环和
   Driver。没有中断业务，`Clock` 留空。
3. [template_driver.c](template_driver.c) 在唯一的 MPT 中等待、采样、
   输出“输入值 × 增益”。非零周期保证每轮都会让出执行权。
   每次采样后从本轮时间开始下一次等待，前台迟到时不会连续补采。

### 可复现的检查

- 增益是单字节消息。向 A 连发 2、3，向 B 发 4。通知位可能合并，
  因此 Class 每轮最多取一条，即使没有新事件也继续检查消息环。
  消息只在同一个前台上下文收发。
- A 在第 8 µs 等待期间收到 `TEMPLATE_STOP`。Driver 收到
  `MPT_ACTION_CANCEL`，通过 `MPT_DEFER` 将输出归零。A 在第 11 µs
  重启，第 21 µs 才首次采样。第 19 µs 的重复启动不会改变期限。
  B 在第 7、13、19 µs 照常采样。同轮启停时停止优先。
- B 采样失败后锁存错误。只有端口恢复且输出为零，`TEMPLATE_RESET`
  才能清除故障。随后需要单独启动。复位保留注册信息和消息环。

## 进阶示例 · 异步校准后启动

运行 `make -C example/template calibration` 可单独验证
[calibration.c](calibration.c)。这个程序直接逐轮调用 Class 的
`sensor_Start`，便于观察一个有终点的启动操作。

原生 `switch` 选择读取已有零点，或等待 Driver 完成一次现场校准。
启动模式在操作期间保持不变。测量分支用独立的大括号限定
`MPT_DEFER` 的作用域，退出时关掉临时参考源。两个分支都显式调用
`MPT_FINISH()`。正常启动后保留供电，取消或失败时由外层
`MPT_ERRDEFER` 断电。

`MPT_AWAIT_OP_TIMEOUT` 给测量 5 ms。主动取消或到期时，Driver 撤销请求，
硬件仍忙就返回 `MPT_PENDING`。父流程保留电源和参考源，后续轮次继续
取消，直到硬件确认停机。主动取消成功返回 `MPT_COMPLETE`，超时返回
`MODUS_ETIMEDOUT`，驱动故障返回 `MODUS_EIO`。这些路径都保留原零点。

## 移植

移植时用板级端口替换模拟寄存器，去掉主机的 `MTIME_RAW_SOURCE`
编译选项并接入实际时钟。详见 [V0.7 接口约定](../../docs/v0.7/interfaces.md)。
