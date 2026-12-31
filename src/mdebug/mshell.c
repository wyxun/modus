#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "mshell.h"
#include "trace_fmt.h"
#include "mbase.h"
#include "arch/interrupt.h"
#include "global_define.h"
#include "mdebug/util_debug.h"

/*============================ RTT 默认后端 ==================================*/
#if MSHELL_USE_RTT_DEFAULT
#   include "segger_rtt/SEGGER_RTT.h"

static unsigned s_rtt_read(char *pchBuf, unsigned hwSize)
{
    return SEGGER_RTT_Read(0, pchBuf, hwSize);
}

static void s_rtt_write(const char *pchBuf, unsigned hwSize)
{
    SEGGER_RTT_Write(0, pchBuf, hwSize);
}

static const mshell_io_t s_tRttIO = {
    .pfcnRead  = s_rtt_read,
    .pfcnWrite = s_rtt_write,
};
#endif /* MSHELL_USE_RTT_DEFAULT */

/*============================ PRIVATE DATA ==================================*/

typedef enum {
    MSHELL_LINE_READY,
    MSHELL_LINE_TOO_LONG,
    MSHELL_LINE_LOST
} mshell_line_state_t;

typedef struct {
    char   achLine[MSHELL_LINE_SIZE];
    size_t chLen;
    char   chPrev;
    mshell_line_state_t eLineState;
} mshell_cb_t;

static const mshell_cmd_t *s_aptCmds[MSHELL_MAX_CMDS];
static uint8_t             s_chCmdCount = 0;
static mshell_cb_t         s_tShell;
static const mshell_io_t  *s_ptIO = NULL; /* 当前 I/O 后端               */

/*============================ PRIVATE HELPERS ===============================*/

void mshell_Write(const char *pchStr)
{
    if (s_ptIO == NULL || s_ptIO->pfcnWrite == NULL || pchStr == NULL) {
        return;
    }
    s_ptIO->pfcnWrite(pchStr, (unsigned)strlen(pchStr));
}

/*============================ BUILTIN: help =================================*/

static void cmd_help(const char *args)
{
    (void)args;
    mshell_Write("\r\nAvailable commands:\r\n");
    for (uint8_t i = 0; i < s_chCmdCount; i++) {
        mshell_Write("  ");
        mshell_Write(s_aptCmds[i]->pchName);
        mshell_Write("\t\t");
        mshell_Write(s_aptCmds[i]->pchHelp);
        mshell_Write("\r\n");
    }
}

/*============================ BUILTIN: ver ==================================*/

/* Replies belong to the active console even when Trace is disabled or
 * routed to a different port. Expand the library version at compile time. */
#define MSHELL_STRING_(x) #x
#define MSHELL_STRING(x) MSHELL_STRING_(x)

static void cmd_ver(const char *args)
{
    (void)args;
    mshell_Write("MODUS v" MSHELL_STRING(MODUS_PURPOSE) "."
                 MSHELL_STRING(MODUS_INTERFACE_VERSION) "."
                 MSHELL_STRING(MODUS_MAJOR_VERSION) "."
                 MSHELL_STRING(MODUS_MINOR_VERSION) "\r\n");
}

/*============================ BUILTIN: list =================================*/

/**
 * @brief Snapshot flags without consuming events or masking output.
 * @param ptBase Published object.
 * @return Current flags, which may change after this read.
 */
static uint32_t mshell_PeekEvents(const modus_base_t *ptBase)
{
    if (__atomic_always_lock_free(sizeof(ptBase->wEvent), 0)) {
        return __atomic_load_n(&ptBase->wEvent, __ATOMIC_RELAXED);
    }
    const modus_irq_state_t wMask = modus_irq_save();
    const uint32_t wEvent = ptBase->wEvent;
    modus_irq_restore(wMask);
    return wEvent;
}

/**
 * @brief Show registered objects in dispatch order.
 * @param args Unused.
 */
static void cmd_list(const char *args)
{
    (void)args;
    const modus_base_t *ptBase = mbase_First();
    if (ptBase == NULL) {
        mshell_Write("No objects registered.\r\n");
        return;
    }
    mshell_Write("MODUS objects:\r\n");
    for (; ptBase != NULL; ptBase = ptBase->ptNext) {
        const uint32_t wEvent = mshell_PeekEvents(ptBase);
        char value[11];
        mshell_Write("  id=0x");
        mshell_Write(trace_fmt_hex32(ptBase->wId, value));
        mshell_Write("  event=0x");
        mshell_Write(trace_fmt_hex32(wEvent, value));
        mshell_Write("\r\n");
    }
}

/*============================ BUILTIN: post =================================*/

static void cmd_post(const char *args)
{
    const char *p = args;
    uint32_t wId = 0U;
    uint32_t wEvent = 0U;

    if (mshell_ParseHex(&p, &wId) != MSHELL_PARSE_OK ||
        mshell_ParseHex(&p, &wEvent) != MSHELL_PARSE_OK ||
        !mshell_AtEnd(p) || wId == 0U || wEvent == 0U) {
        mshell_Write("Usage: post <id_hex> <event_hex>\r\n");
        return;
    }
    char value[12];
    const int wRet = mbase_EventPost(wId, wEvent);
    if (wRet == MODUS_SUCCESS) {
        mshell_Write("Event 0x");
        mshell_Write(trace_fmt_hex32(wEvent, value));
        mshell_Write(" posted to id=0x");
        mshell_Write(trace_fmt_hex32(wId, value));
    } else {
        mshell_Write("post failed: err=");
        mshell_Write(trace_fmt_int32(wRet, value));
    }
    mshell_Write("\r\n");
}

/*============================ BUILTIN: log ==================================*/
/*
 * 用法:
 *   log          — 显示各级别当前开关状态
 *   log -E/-W/-I/-D/-T  — 切换对应级别（可组合，空格分隔），例：log -I -D
 *
 * g_chGLogMask 各位：bit0=E  bit1=W  bit2=I  bit3=D  bit4=T
 */

static void print_log_status(void)
{
    mshell_Write("Log mask:  ");
    mshell_Write((g_chGLogMask & MLOG_MASK_E) ? "[E]" : "( )");
    mshell_Write((g_chGLogMask & MLOG_MASK_W) ? "[W]" : "( )");
    mshell_Write((g_chGLogMask & MLOG_MASK_I) ? "[I]" : "( )");
    mshell_Write((g_chGLogMask & MLOG_MASK_D) ? "[D]" : "( )");
    mshell_Write((g_chGLogMask & MLOG_MASK_T) ? "[T]" : "( )");
    mshell_Write("\r\n");
}

static void cmd_log(const char *args)
{
    const char *p = mshell_SkipSpaces(args);

    if (*p == '\0') {
        /* 无参数：仅显示当前状态 */
        print_log_status();
        return;
    }

    /* 解析一个或多个 -E/-W/-I/-D 参数，每个 toggle 对应 bit */
    while (*p != '\0') {
        if (*p == '-' && *(p + 1) != '\0') {
            p++; /* skip '-' */
            uint8_t chBit = 0;
            switch (*p) {
                case 'E': case 'e': chBit = MLOG_MASK_E; break;
                case 'W': case 'w': chBit = MLOG_MASK_W; break;
                case 'I': case 'i': chBit = MLOG_MASK_I; break;
                case 'D': case 'd': chBit = MLOG_MASK_D; break;
                case 'T': case 't': chBit = MLOG_MASK_T; break;
                default: break;
            }
            if (chBit) {
                g_chGLogMask ^= chBit; /* toggle 对应位 */
            }
            p++;
        } else {
            p++;
        }
        /* 跳至下一个 token */
        while (*p && *p != ' ' && *p != '\t') p++;
        p = mshell_SkipSpaces(p);
    }
    print_log_status();
}

/*============================ BUILTIN COMMAND TABLE =========================*/

static const mshell_cmd_t s_tCmdHelp = {
    "help", cmd_help, "Show all commands"
};
static const mshell_cmd_t s_tCmdVer = {
    "ver",  cmd_ver,  "Show MODUS version"
};
static const mshell_cmd_t s_tCmdList = {
    "list", cmd_list, "List MODUS mbase objects (id / event)"
};
static const mshell_cmd_t s_tCmdPost = {
    "post", cmd_post, "Post event: post <id_hex> <event_hex>"
};
static const mshell_cmd_t s_tCmdLog = {
    "log",  cmd_log,
    "Toggle log levels: log [-E][-W][-I][-D][-T] | no arg=show status"
};

/*============================ DISPATCH ======================================*/

static void dispatch(void)
{
    const char *pch = mshell_SkipSpaces(s_tShell.achLine);
    if (*pch == '\0') return; /* 空行忽略 */

    /* 定位命令名结束 */
    const char *pchEnd = pch;
    while (*pchEnd != ' ' && *pchEnd != '\t' && *pchEnd != '\0') {
        pchEnd++;
    }
    const size_t wNameLen = (size_t)(pchEnd - pch);

    for (uint8_t i = 0; i < s_chCmdCount; i++) {
        if (strlen(s_aptCmds[i]->pchName) == wNameLen &&
            memcmp(s_aptCmds[i]->pchName, pch, wNameLen) == 0) {
            s_aptCmds[i]->pfcnHandle(mshell_SkipSpaces(pchEnd));
            return;
        }
    }
    mshell_Write("Unknown command. Type 'help'.\r\n");
}

/*============================ PUBLIC API ====================================*/

void mshell_SetIO(const mshell_io_t *ptIO)
{
    if (ptIO == s_ptIO) {
        return;
    }
    /* An inactive backend may still have the suffix of a damaged line.
     * A delimiter from another backend cannot validate that suffix. */
    if (s_ptIO != NULL) {
        s_tShell.chLen = 0U;
        s_tShell.eLineState = MSHELL_LINE_LOST;
    }
    s_tShell.chPrev = 0;
    s_ptIO = ptIO;
}

int mshell_RegisterCmd(uintptr_t wAddr, uintptr_t wUnused)
{
    (void)wUnused;
    const mshell_cmd_t *ptCmd = (const mshell_cmd_t *)wAddr;
    if (ptCmd == NULL || ptCmd->pchName == NULL ||
        ptCmd->pchName[0] == '\0' || ptCmd->pfcnHandle == NULL) {
        return MODUS_EINVAL;
    }
    if (s_chCmdCount >= MSHELL_MAX_CMDS) return MODUS_ENOMEM;
    s_aptCmds[s_chCmdCount++] = ptCmd;
    return MODUS_SUCCESS;
}

void mshell_Poll(void)
{
    /* 延迟初始化（只执行一次） */
    static bool s_bInited = false;

    if (!s_bInited) {
        s_bInited = true;

        /* 若用户未设置 IO，使用 RTT 默认后端 */
#if MSHELL_USE_RTT_DEFAULT
        if (s_ptIO == NULL) {
            s_ptIO = &s_tRttIO;
        }
#endif
        /* 内置命令排在用户命令之后（用户命令优先显示在 help 列表中） */
        #define SAFE_REG_CMD(cmd)                                               \
            do {                                                                \
                if (s_chCmdCount < MSHELL_MAX_CMDS) {                           \
                    s_aptCmds[s_chCmdCount++] = &cmd;                           \
                } else {                                                        \
                    MLOGF(W, "[mshell] too many commands, skip builtin: %s\r\n",\
                          cmd.pchName);                                         \
                }                                                               \
            } while(0)

        SAFE_REG_CMD(s_tCmdHelp);
        SAFE_REG_CMD(s_tCmdVer);
        SAFE_REG_CMD(s_tCmdList);
        SAFE_REG_CMD(s_tCmdPost);
        SAFE_REG_CMD(s_tCmdLog);
        #undef SAFE_REG_CMD

        mshell_Write("\r\n[mshell] ready. Type 'help'.\r\n> ");
    }

    if (s_ptIO == NULL || s_ptIO->pfcnRead == NULL) return;

    char     achBuf[8];
    unsigned hwRead = s_ptIO->pfcnRead(achBuf, sizeof(achBuf));
    if (hwRead == 0) return;
    if (hwRead > sizeof(achBuf)) {
        /* Neither a previous CR nor this batch can frame the next line. */
        s_tShell.chPrev = 0;
        s_tShell.chLen = 0U;
        s_tShell.eLineState = MSHELL_LINE_LOST;
        return;
    }

    for (unsigned i = 0; i < hwRead; i++) {
        char c = achBuf[i];

        /* 处理 \r\n：如果当前是 \n 且上一个是 \r，则跳过 */
        if (c == '\n' && s_tShell.chPrev == '\r') {
            s_tShell.chPrev = c;
            continue;
        }
        s_tShell.chPrev = c;

        /* 回车/换行：执行命令 */
        if (c == '\r' || c == '\n') {
            if (s_tShell.eLineState != MSHELL_LINE_READY) {
                mshell_Write(s_tShell.eLineState == MSHELL_LINE_LOST
                             ? "\r\nInput data lost.\r\n> "
                             : "\r\nInput line too long.\r\n> ");
                s_tShell.chLen = 0U;
                s_tShell.eLineState = MSHELL_LINE_READY;
            } else if (s_tShell.chLen > 0U) {
                mshell_Write("\r\n");
                s_tShell.achLine[s_tShell.chLen] = '\0';
                dispatch();
                s_tShell.chLen = 0U;
                mshell_Write("> ");
            } else {
                /* 忽略空行 */
                mshell_Write("\r\n> ");
            }
            continue;
        }

        if (s_tShell.eLineState != MSHELL_LINE_READY) {
            continue;
        }

        /* 退格/DEL：删除最后一个字符 */
        if (c == '\b' || c == 0x7F) {
            if (s_tShell.chLen > 0U) {
                s_tShell.chLen--;
                mshell_Write("\b \b");
            }
            continue;
        }

        /* Silently skipping an unsupported byte can change a number's sign. */
        if (c != '\t' && (c < 0x20 || c >= 0x7F)) {
            s_tShell.eLineState = MSHELL_LINE_LOST;
            continue;
        }
        if (s_tShell.chLen < (MSHELL_LINE_SIZE - 1U)) {
            s_tShell.achLine[s_tShell.chLen++] = c;
        } else {
            s_tShell.eLineState = MSHELL_LINE_TOO_LONG;
        }
    }
}
