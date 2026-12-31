#include "mdebug/mshell.h"
#include "mbase.h"
#include "mdebug/util_debug.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static char s_input[512];
static size_t s_input_length;
static size_t s_input_offset;
static char s_output[4096];
static size_t s_output_length;
static unsigned s_handler_calls;
static unsigned s_wReadFault;
static char s_last_args[MSHELL_LINE_SIZE];

static const modus_base_t *s_ptFirst = NULL;

/** @brief Read the fake registry. @return Its first object or NULL. */
const modus_base_t *mbase_First(void)
{
    return s_ptFirst;
}

int mbase_EventPost(uint32_t id, uint32_t event)
{
    assert(event == 0x80000000U);
    return id == 4U ? MODUS_SUCCESS : MODUS_ENODEV;
}

static unsigned fake_read(char *buffer, unsigned capacity)
{
    size_t remaining = s_input_length - s_input_offset;
    size_t count = remaining < capacity ? remaining : capacity;
    memcpy(buffer, &s_input[s_input_offset], count);
    s_input_offset += count;
    if (s_wReadFault != 0U) {
        const unsigned wFault = s_wReadFault;
        s_wReadFault = 0U;
        return wFault;
    }
    return (unsigned)count;
}

static void fake_write(const char *buffer, unsigned length)
{
    size_t available = sizeof(s_output) - s_output_length - 1U;
    size_t count = length < available ? length : available;
    memcpy(&s_output[s_output_length], buffer, count);
    s_output_length += count;
    s_output[s_output_length] = '\0';
}

static void capture_command(const char *args)
{
    s_handler_calls++;
    (void)snprintf(s_last_args, sizeof(s_last_args), "%s", args);
}

static const mshell_cmd_t s_capture_command = {
    "capture", capture_command, "Capture arguments"
};

static void feed_and_poll(const char *text, size_t length)
{
    if (s_input_offset == s_input_length) {
        s_input_offset = 0U;
        s_input_length = 0U;
    }
    assert(length <= sizeof(s_input) - s_input_length);
    memcpy(&s_input[s_input_length], text, length);
    s_input_length += length;
    while (s_input_offset < s_input_length) {
        mshell_Poll();
    }
}

/** @brief Check empty and populated lists without consuming events. */
static void check_list(void)
{
    modus_base_t low = {.wId = 1U, .wEvent = 2U};
    const modus_base_t high = {.wId = 4U, .wEvent = 8U, .ptNext = &low};
    feed_and_poll("list\r", 5U);
    assert(strstr(s_output, "No objects registered.\r\n") != NULL);

    s_ptFirst = &high;
    feed_and_poll("list\r", 5U);
    assert(strstr(s_output, "MODUS objects:\r\n"
                            "  id=0x00000004  event=0x00000008\r\n"
                            "  id=0x00000001  event=0x00000002\r\n") != NULL);
    assert(high.wEvent == 8U && low.wEvent == 2U);
    s_ptFirst = NULL;
}

int main(void)
{
    const mshell_io_t io = { fake_read, fake_write };
    char full_line[MSHELL_LINE_SIZE + 2U];
    size_t command_length = strlen("capture ");

    assert(mshell_RegisterCmd((uintptr_t)&s_capture_command, 0U)
           == MODUS_SUCCESS);
    const mshell_cmd_t bad = {.pchName = "bad"};
    assert(mshell_RegisterCmd((uintptr_t)&bad, 0U) == MODUS_EINVAL);
    mshell_SetIO(&io);
    g_chGLogMask = 0U;
    check_list();
    feed_and_poll("ver\r", 4U);
    char version[48];
    (void)snprintf(version, sizeof(version), "MODUS v%d.%d.%d.%d\r\n",
                   MODUS_PURPOSE, MODUS_INTERFACE_VERSION,
                   MODUS_MAJOR_VERSION, MODUS_MINOR_VERSION);
    assert(strstr(s_output, version) != NULL);
    feed_and_poll("post 4 80000000\r", sizeof("post 4 80000000\r") - 1U);
    assert(strstr(s_output, "Event 0x80000000 posted to id=0x00000004\r\n"));
    feed_and_poll("post F 80000000\r", sizeof("post F 80000000\r") - 1U);
    assert(strstr(s_output, "post failed: err=-19\r\n"));
    feed_and_poll("capture\tone two\r\n", strlen("capture\tone two\r\n"));
    assert(s_handler_calls == 1U);
    assert(strcmp(s_last_args, "one two") == 0);

    memcpy(full_line, "capture ", command_length);
    memset(&full_line[command_length], 'x', MSHELL_LINE_SIZE - 1U
           - command_length);
    full_line[MSHELL_LINE_SIZE - 1U] = '\n';
    feed_and_poll(full_line, MSHELL_LINE_SIZE);
    assert(s_handler_calls == 2U);
    assert(strlen(s_last_args) == MSHELL_LINE_SIZE - 1U - command_length);

    memset(full_line, 'x', MSHELL_LINE_SIZE + 1U);
    memcpy(full_line, "capture ", command_length);
    full_line[MSHELL_LINE_SIZE + 1U] = '\n';
    feed_and_poll(full_line, MSHELL_LINE_SIZE + 2U);
    assert(s_handler_calls == 2U);
    assert(strstr(s_output, "Input line too long.") != NULL);

    feed_and_poll("capture\trecovered\n", strlen("capture\trecovered\n"));
    assert(s_handler_calls == 3U);
    assert(strcmp(s_last_args, "recovered") == 0);

    feed_and_poll("capture abc\bX\n", strlen("capture abc\bX\n"));
    assert(s_handler_calls == 4U);
    assert(strcmp(s_last_args, "abX") == 0);

    /* A backend reporting an impossible count invalidates the whole read. */
    s_wReadFault = 9U;
    feed_and_poll("capture\r", 8U);
    assert(s_handler_calls == 4U);
    feed_and_poll("capture unsafe\r\n", strlen("capture unsafe\r\n"));
    assert(s_handler_calls == 4U);
    assert(strstr(s_output, "Input data lost.") != NULL);

    /* A gap after CR must not swallow the next trusted LF as a CRLF. */
    feed_and_poll("capture ok\r", strlen("capture ok\r"));
    assert(s_handler_calls == 5U);
    s_wReadFault = MSHELL_READ_LOST;
    mshell_Poll();
    feed_and_poll("\ncapture next\r", strlen("\ncapture next\r"));
    assert(s_handler_calls == 6U);
    assert(strcmp(s_last_args, "next") == 0);

    /* Fragmented input cannot be repaired by backspace or a second gap. */
    feed_and_poll("capture ", 8U);
    const size_t wBefore = s_output_length;
    s_wReadFault = MSHELL_READ_LOST;
    feed_and_poll("\r", 1U);
    feed_and_poll("0.5\b", 4U);
    s_wReadFault = MSHELL_READ_LOST;
    mshell_Poll();
    mshell_Poll();
    feed_and_poll(" 0.1\r\n", 6U);
    assert(s_handler_calls == 6U);
    assert(strcmp(s_output + wBefore, "\r\nInput data lost.\r\n> ") == 0);
    feed_and_poll("capture clean\n", strlen("capture clean\n"));
    assert(s_handler_calls == 7U);
    assert(strcmp(s_last_args, "clean") == 0);

    /* Dropping any of the UTF-8 minus bytes would reverse the setpoint. */
    const size_t wBadInput = s_output_length;
    feed_and_poll("capture \xe2", 9U);
    mshell_Poll();
    feed_and_poll("\x88\x92", 2U);
    feed_and_poll("0.5\b\r\n", 6U);
    assert(s_handler_calls == 7U);
    assert(strcmp(s_output + wBadInput, "\r\nInput data lost.\r\n> ") == 0);

    /* Embedded NUL, unsupported control and invalid prefix each poison
     * only that line. A clean command can follow in the same read. */
    static const char s_achBytes[] =
        "cap\0ture bad\r"
        "capture 1\x1b" "2\n"
        "\xff" "capture 3\r\n"
        "capture\t-0.5X\x7f\r";
    feed_and_poll(s_achBytes, sizeof(s_achBytes) - 1U);
    assert(s_handler_calls == 8U);
    assert(strcmp(s_last_args, "-0.5") == 0);

    /* An extra 256 bytes must never alias an existing short command. */
    const size_t wName = strlen("capture");
    char achAlias[sizeof("capture") - 1U + 256U + sizeof(" 0.5\r") - 1U];
    memcpy(achAlias, "capture", wName);
    memset(achAlias + wName, 'X', 256U);
    memcpy(achAlias + wName + 256U, " 0.5\r", sizeof(" 0.5\r") - 1U);
    feed_and_poll(achAlias, sizeof(achAlias));
    assert(s_handler_calls == 8U);
    if (sizeof(achAlias) <= MSHELL_LINE_SIZE) {
        assert(strstr(s_output, "Unknown command.") != NULL);
    }

    /* An input boundary cannot join two different transports. */
    static const mshell_io_t s_tOther = { fake_read, fake_write };
    feed_and_poll("capture ", 8U);
    mshell_SetIO(&s_tOther);
    feed_and_poll("0.5\r", 4U);
    assert(s_handler_calls == 8U);

    feed_and_poll("capture ", 8U);
    mshell_SetIO(&s_tOther);
    feed_and_poll("-0.5\r", 5U);
    assert(s_handler_calls == 9U);
    assert(strcmp(s_last_args, "-0.5") == 0);

    mshell_SetIO(&io);
    feed_and_poll("\ncapture good\r", sizeof("\ncapture good\r") - 1U);
    assert(s_handler_calls == 10U);
    assert(strcmp(s_last_args, "good") == 0);

    /* A delimiter from B cannot authorize the queued suffix from A. */
    feed_and_poll("unknown ", 8U);
    mshell_SetIO(&s_tOther);
    feed_and_poll("\n", 1U);
    mshell_SetIO(&io);
    feed_and_poll("capture stale\r", sizeof("capture stale\r") - 1U);
    assert(s_handler_calls == 10U);
    feed_and_poll("capture next\r", sizeof("capture next\r") - 1U);
    assert(s_handler_calls == 11U);
    assert(strcmp(s_last_args, "next") == 0);

    mshell_Write("direct reply\r\n");
    assert(strstr(s_output, "direct reply\r\n") != NULL);
    return 0;
}
