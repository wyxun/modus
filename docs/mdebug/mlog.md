# Modus V0.7 日志与 Trace

在引入 [modus.mk](../../modus.mk) 前设置 `MODUS_USE_LOG := 1`。包含 `modus.h` 即可使用日志宏。只需日志时可保持 `MSHELL_ENABLE := 0`，构建仍会链接 Trace 和格式化器。V0.7 的 [Trace 接口](../../src/mdebug/trace.h) 使用普通 C 函数表，类型分派由 C11 `_Generic` 完成。

## 选择调用方式

```c
#include "modus.h"

void app_Report(void)
{
#ifndef __NO_USE_LOG__
    const uint16_t samples[] = {0x1234U, 0xABCDU};
    MLOG(I, "ready\r\n");
    MLOG(T, samples, 2U);
    MLOGF(I, "ticks=%llu\r\n", (unsigned long long)mtime_RawNow());
#endif
}
```

- `MLOG(level, value)` 输出等级前缀和一个值。`char *` 或 `const char *` 按 NUL 结尾的文本处理。8、16、32 位有符号整数按十进制输出，无符号整数按固定位数十六进制输出。还支持普通 `int`、`unsigned int`、`float` 和 `double`。标量和字符串不自动换行。
- `MLOG(level, data, count)` 输出整数数组的十六进制内容并换行。`count` 是**元素个数**，类型为 `uint_fast16_t`。支持 8、16、32 位有符号和无符号整数的普通或只读指针。有符号元素按位显示。示例的数组占 4 B，传入的数量为 2。
- `MLOGF(level, "格式", ...)` 用字符串字面量指定格式。输出 64 位整数时，按实际有符号性转成 `long long` 或 `unsigned long long`，配合 `%lld` 或 `%llu`。日志参数只用于观测，切勿把必须执行的状态更新写进参数。
- 需要源码位置时，`MLOG_PRINTF(text)` 和 `GVAL_PRINTF(expr)` 以 I 级记录文本或 `int` 值。`GERR_PRINTF(code)` 以 E 级记录错误名和原始错误码，支持负的 Modus 错误码。见 [mlog.h](../../src/mlog.h)。

[轻量格式化器](../../src/mdebug/util_debug.c) 支持 `%d`、`%i`、`%u`、`%x`、`%X`、`%p`、`%s`、`%c`、`%f` 和 `%%`。整数可加 `l` 或 `ll`，传入类型要与格式匹配，`%p` 传 `void *`。数字宽度与精度会跳过，避免使用 `%zu`、`%.*s` 等未支持的格式。`%f` 将参数降为单精度再输出。主机和 MCU 的小数位数、十六进制大小写和数组排版可能不同。MCU 定点格式化时非有限值显示 `nan` 或 `inf`，舍入后的整数幅值达到 2³¹ 时显示 `ovf`。负无穷和负溢出保留负号。不要使用假设浮点数始终有限的优化来验证这些诊断。

## 日志开关

[util_debug.h](../../src/mdebug/util_debug.h) 同时检查 `MODUS_LOG_LEVEL` 和 `g_chGLogMask`。开启日志时编译级别默认 `MODUS_LOG_LEVEL_INFO`，运行期掩码 `MLOG_MASK_DEFAULT` 默认 `0x1F`。

| 日志标记 | 最低编译级别 | 运行期掩码位 |
| --- | --- | --- |
| `E` | `MODUS_LOG_LEVEL_ERROR`（1） | `MLOG_MASK_E`，bit 0 |
| `W` | `MODUS_LOG_LEVEL_WARN`（2） | `MLOG_MASK_W`，bit 1 |
| `I` | `MODUS_LOG_LEVEL_INFO`（3） | `MLOG_MASK_I`，bit 2 |
| `D` | `MODUS_LOG_LEVEL_DEBUG`（4） | `MLOG_MASK_D`，bit 3 |
| `T` | `MODUS_LOG_LEVEL_INFO`（3） | `MLOG_MASK_T`，bit 4 |

- `MODUS_USE_LOG := 0` 是 Makefile 默认值，会定义 `__NO_USE_LOG__`，使 `MLOG` 和 `MLOGF` 为空操作。
- 开启日志后，可通过编译选项 `-DMODUS_LOG_LEVEL=MODUS_LOG_LEVEL_DEBUG` 开放 D 级。未通过级别或掩码检查时，`MLOG` 和 `MLOGF` 不求值消息参数。编译器仍会检查启用宏里的表达式类型。
- 在 [Shell](mshell.md) 中输入 `log` 查看掩码，`log -I -T` 分别翻转 I 和 T 两位。改变掩码无法打开编译级别排除的输出。
- `TRACE_TOSTR`、`LOG_OUT`、`TRACE.ToString` 和 `util_debug_Printf` 直接输出，绕过上述过滤。直接调用时须确保构建包含 Trace。C99 或 C++ 单独接入调试头文件时使用显式方法和 `MLOGF`，C11 调用方可用 `MLOG` 与泛型宏。

## 输出后端

`MODUS_HOST := 1` 将 Trace 输出到标准输出。裸机默认使用 RTT 0 号上行通道，波形默认使用 1 号。`TRACE.Init(NULL)` 保留初始化入口，当前不切换后端，也不会初始化波形采集。`mshell_SetIO` 只影响 Shell 的 I/O。

若要让 MCU 日志走板级串口，可在 `MODUS_CFG_USER_CONFIG_INCLUSION` 指定的头文件中提供写入函数声明和宏。必须让 [trace.c](../../src/mdebug/trace.c) 编译时看到配置，并在首次日志输出前准备好串口。

```c
#include <stdint.h>

void board_WriteString(const char *text);
void board_WriteBuffer(const char *data, uint_fast16_t size);

#define TRACE_MCU_WRITE_STRING(s)    board_WriteString(s)
#define TRACE_MCU_WRITE_BUFFER(p, n) board_WriteBuffer((p), (n))
```

`TRACE_MCU_WRITE_STRING` 接收 NUL 结尾的字符串。`TRACE_MCU_WRITE_BUFFER` 接收指定长度的文本片段，可用于 `TRACE.ToString.Buffer(data, size)`。仅自定义字符串回调时，片段按字符转发给它。异步传输要在回调返回前拷贝数据。

一次日志可能分多次写出。避免在高频 ISR、临界区和故障处理程序中格式化文本，可由前台读取状态快照，或按预算使用[波形采集](mwaveform.md)。运行 `python src/mdebug/tests/run_tests.py` 可核对过滤、类型分派和后端输出。
