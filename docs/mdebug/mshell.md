# Modus V0.7 命令行（MShell）

在引入 [modus.mk](../../modus.mk) 前设置 `MSHELL_ENABLE := 1`，并包含 [mdebug/mshell.h](../../src/mdebug/mshell.h)。日志有独立的 `MODUS_USE_LOG` 开关。主机构建 `MODUS_HOST := 1` 关闭默认 RTT 输入，须提供控制台后端。只有同时启用 Shell 和日志的非主机构建才会加入架构专用调试命令和适用的异常处理文件。完整示例见 [POSIX UART](../../example/posix_uart/main.c)。

## 注册与调度

1. 在一个 C 源文件的文件作用域用 `MODUS_SHELL_CMD` 声明命令。宏生成只读命令描述和 `init_infos` 记录。链接时保留该段和对齐，见[启动约定](../v0.7/interfaces.md)。
2. `modus_Init(&hw)` 扫描记录并调用 `mshell_RegisterCmd`。命令表满时返回 `MODUS_ENOMEM`。启动会继续处理其他记录并返回首个错误，应用应检查结果。
3. 首次 `mshell_Poll()` 在已有命令后追加 `help`、`ver`、`list`、`post`、`log`。`MSHELL_MAX_CMDS` 默认 16，含架构命令和内置命令。没有空位的内置命令会跳过。重名时先注册的命令先匹配。
4. 每轮 `modus_Run()` 先执行 `mdi_Service()` 和各 Class 的 Run，再调用 `mshell_Poll()`，最后轮询已启用的波形模块。命令回调在前台同步执行。长操作可投递事件交给所属 Class 推进，避免在回调中等待硬件。

## 选择控制台

裸机默认启用 `MSHELL_USE_RTT_DEFAULT`。首次 Poll 时若尚未绑定后端，Shell 采用 SEGGER RTT 的 0 号通道。默认上行缓冲 `BUFFER_SIZE_UP` 为 1024 B，下行 `BUFFER_SIZE_DOWN` 为 64 B。两个缓冲区独立于 Shell 行缓冲。

自定义 UART、USB CDC 或主机控制台时，让板级提供下列两个回调。`mshell_SetIO` 借用接口表，表和底层资源须在使用期间有效。示例假设板级已配置时间源，并选择在初始化失败时返回错误。

```c
#include "modus.h"
#include "mdebug/mshell.h"

#if MSHELL_ENABLE
extern unsigned board_ReadConsole(char *dst, unsigned capacity);
extern void board_WriteConsole(const char *data, unsigned size);

static const mshell_io_t s_tConsole = {
    .pfcnRead = board_ReadConsole,
    .pfcnWrite = board_WriteConsole,
};
#endif

int app_Start(uint32_t timer_hz)
{
    modus_t hw = {0};
    if (!mtime_Init(timer_hz)) {
        return MODUS_EIO;
    }
#if MSHELL_ENABLE
    mshell_SetIO(&s_tConsole);
#endif
    return modus_Init(&hw);
}
```

启动成功后在主循环持续调用 `modus_Run()`。使用 SysTick 的板级端口还需在中断入口调用 `mtime_OnSysTick()`，见[时间端口迁移](../v0.7/migration.md)。

- `pfcnRead` 非阻塞读取，返回 0 到容量之间的实际字节数，无数据立即返回 0。每次 Poll 当前最多读取 8 B，单条命令可跨多轮。
- `pfcnWrite` 接收指定长度的字节，输入不保证以 NUL 结尾。写入也要控制耗时。若异步发送，返回前先拷贝需要保留的数据。
- `mshell_Write` 接收 NUL 结尾的字符串，直接调用当前 Shell 后端。没有可用后端时忽略输出。`mshell_SetIO` 只切换 Shell，Trace 的输出位置由[日志配置](mlog.md)决定。

### 输入丢失与切换后端

`MSHELL_LINE_SIZE` 默认 64 B，含结尾 NUL，最多接收 63 B。可打印 ASCII 和 Tab 可进入行缓冲，退格和 DEL 删除前一字符。CR、LF 或 CRLF 结束命令。负号用 ASCII `-`。

| 情况 | 后端与 Shell 的处理 |
| --- | --- |
| 超长命令 | 丢弃整行，换行时报告 `Input line too long.`，不执行前缀 |
| NUL、UTF-8 负号 `−` 等不支持的字节 | 整行失效，后续可信 CR 或 LF 到达时报告 `Input data lost.` |
| 接收丢失或传输错误 | 后端先丢弃边界不可信的队列数据，再返回 `MSHELL_READ_LOST`。任何超出容量的返回值都会使本批数据与行前缀失效。Shell 在后续可信换行后恢复 |
| 切换输入源或切回原源 | 在两次 Poll 之间调用 `mshell_SetIO`。旧行作废，丢弃新源首个可信 CR 或 LF 之前的输入。首次绑定和重复绑定同一对象不触发该处理 |

使用 [MDI Stream](../../src/mdi/README.md) 的后端必须检查读取状态。`MDI_OVERRUN` 可以同时带有已读字节。此时按丢失处理，丢弃本批以及受影响的排队数据，防止遗漏符号、数字或换行后执行了另一条有效命令。

## 编写命令

回调参数是命令名之后的只读字符串，已跳过开头的空格与 Tab，无参数时为空字符串。先将所有参数读到局部变量，检查尾部、范围和设备状态，再更新业务数据。以下示例只在完整命令合法时修改前台持有的设定值。

```c
#include "mdebug/mshell.h"

#if MSHELL_ENABLE
static uint32_t s_wLevel;

static void app_Level(const char *args)
{
    const char *cursor = args;
    uint32_t level = 0U;
    if (mshell_Parse(&cursor, &level) != MSHELL_PARSE_OK ||
        !mshell_AtEnd(cursor) || level > 100U) {
        mshell_Write("level <0..100>\r\n");
        return;
    }
    s_wLevel = level;
    mshell_Write("OK\r\n");
}

MODUS_SHELL_CMD(level, app_Level, "Set level <0..100>");
#endif
```

[参数解析器](../../src/mdebug/mshell_parse.h) 只读输入，无需动态分配。分隔符为空格和 Tab。游标及 token 均借用回调参数，回调返回后不得继续使用。

| 接口 | 约定 |
| --- | --- |
| `mshell_ConsumeWord` | 完整、区分大小写地匹配一个子命令 |
| `mshell_NextToken` | 返回含地址与长度的视图，不保证 token 以 NUL 结尾 |
| `mshell_AtEnd` | 判断是否只有空白或已到字符串结尾 |
| `mshell_Parse` | C11 按目标指针分派到 8、16、32、64 位有符号或无符号整数、`float`、`bool`。整数按十进制处理，前导零不改变进制，无符号数不接受正负号 |
| `mshell_ParseHex` | 目标为无符号整数，允许裸十六进制或 `0x` 前缀 |
| `mshell_ParseBool` | 接受小写 `true/false`、`on/off` 和 `1/0` |
| `mshell_ParseFloat` | 允许正负号、一个小数点和至少一位数字，例如 `1`、`-0.05`、`+1.25`、`.5`、`1.` |

转换返回 `MSHELL_PARSE_OK`、`MSHELL_PARSE_END`、`MSHELL_PARSE_INVALID`、`MSHELL_PARSE_RANGE` 或 `MSHELL_PARSE_BAD_ARGUMENT`，分别表示成功、无参数、格式错误、超范围和调用参数错误。失败时本次调用的游标和输出值保持不变。独立使用解析器时，C99 和 C++ 调用方可用 `mshell_ParseUint32` 等显式类型接口。

浮点解析只用单精度运算，不支持 `double`、科学计数法、十六进制浮点、NaN、Inf、逗号小数点和单位后缀。脚本应按业务精度输出定点格式，例如 Python 的 `f"{value:.6f}"`。转换溢出返回 `MSHELL_PARSE_RANGE`。极小值可能舍入到带符号的零，非正规数受目标浮点模式影响。长十进制输入与 `strtof` 的舍入结果可能不同。

## 内置命令与输出去向

| 命令 | 行为 |
| --- | --- |
| `help` | 通过 Shell 列出已注册命令和帮助 |
| `ver` | 通过 Shell 报告当前 Modus 版本，不受日志开关及掩码影响 |
| `list` | 按调度顺序只读枚举对象和事件快照，不消费事件。标题和数据都通过当前 Shell 输出 |
| `post <id_hex> <event_hex>` | ID 与事件掩码均为非零十六进制数。调用 `mbase_EventPost`，用法提示和投递结果都通过当前 Shell 输出 |
| `log` 或 `log -I -T` | 通过 Shell 查看或翻转运行期日志位。各选项之间以空格或 Tab 分隔 |

五个内置命令的回复统一走当前 Shell。自定义命令与架构调试命令若使用日志或 `util_debug_Printf`，其输出仍由 Trace 后端负责。可在仓库根目录运行 `python src/mdebug/tests/run_tests.py` 检查解析、受损行恢复和命令输出。
