/**
 * @file    main.c
 * @brief   Binary UART echo with a separate local MShell console.
 * @author  MODUS contributors
 * @date    2026-12-31
 */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#include "modus.h"
#include "mdebug/mshell.h"

enum { UART, CONSOLE, PORT_COUNT };
enum { ECHO_ID = (MODUS_ID_UART << 8) + 1, CHUNK = 128 };

static struct pollfd s_ports[PORT_COUNT] = {
    [UART] = {.fd = -1},
    [CONSOLE] = {.fd = STDIN_FILENO, .events = POLLIN},
};
static volatile sig_atomic_t s_stop;

typedef struct {
    uint32_t wId;
    const struct pollfd *port;
} echo_cfg_t;

typedef struct {
    modus_base_t tBase;
    int fd;
    uint8_t ring[CHUNK + 3]; /* Length prefix and one reserved slot. */
    uint8_t tx[CHUNK];
    size_t offset;
    size_t pending;
    uint64_t total;
    int error;
} echo_t;

/** @brief Classify a failed transfer. @return True for a retry. */
static bool uart_Retry(void)
{
    return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
}

/**
 * @brief Advance one echo, retaining any unwritten suffix across polls.
 * @param parent Registered echo object.
 * @return MODUS_SUCCESS or a latched Ring / device error.
 */
static int echo_Run(uintptr_t parent)
{
    echo_t *self = (echo_t *)parent;
    /* Events can coalesce. Always check the queue when TX is available. */
    (void)mbase_EventPend(&self->tBase);
    if (self->pending == 0U) {
        const int count = mbase_MessagePendFromRing(
            &self->tBase, self->tx, sizeof(self->tx));
        if (count <= 0) {
            self->error = count;
            return count;
        }
        self->offset = 0U;
        self->pending = (size_t)count;
    }

    const ssize_t n = write(self->fd, self->tx + self->offset,
                            self->pending);
    if (n > 0) {
        self->offset += (size_t)n;
        self->pending -= (size_t)n;
        self->total += (uint64_t)n;
    } else if (n < 0 && uart_Retry()) {
        return MODUS_SUCCESS;
    } else {
        self->error = MODUS_EIO;
    }
    return self->error;
}

/**
 * @brief Bind the instance's Ring to its foreground handler.
 * @param object Static instance. @param config Object ID and tty.
 * @return MODUS_SUCCESS or a registration error.
 */
static int echo_Init(uintptr_t object, uintptr_t config)
{
    static const modus_interface_t ops = {.Run = echo_Run};
    echo_t *self = (echo_t *)object;
    const echo_cfg_t *cfg = (const echo_cfg_t *)config;
    if (self == NULL || cfg == NULL || cfg->port == NULL) {
        return MODUS_EINVAL;
    }
    const int result = mbase_CanRegister(&self->tBase, cfg->wId);
    if (result != MODUS_SUCCESS) {
        return result;
    }

    if (cfg->port->fd < 0) {
        return MODUS_ENODEV;
    }
    *self = (echo_t){.fd = cfg->port->fd};
    const modus_base_cfg_t base = {
        .wId = cfg->wId,
        .wParent = object,
        .ptInterface = &ops,
        .pchRingBuffer = self->ring,
        .hwRingSize = sizeof(self->ring),
    };
    return mbase_Init(&self->tBase, &base);
}

MODUS_DECLARE_OBJECT(echo, Echo, .wId = ECHO_ID, .port = &s_ports[UART]);

/** @brief Request a foreground shutdown. @param sig Caught signal. */
static void demo_Stop(int sig)
{
    (void)sig;
    s_stop = 1;
}

/** @brief Leave the demo. @param args Unused command arguments. */
static void demo_Quit(const char *args)
{
    (void)args;
    s_stop = 1;
}
MODUS_SHELL_CMD(quit, demo_Quit, "Restore the serial port and exit");

/** @brief Report progress. @param args Unused command arguments. */
static void demo_Stats(const char *args)
{
    (void)args;
    char line[64] = {0};
    const int n = snprintf(line, sizeof(line),
                           "tx=%" PRIu64 " uptime_ms=%" PRIu32 "\r\n",
                           tEcho.total, mtime_NowMs());
    if (n > 0 && (size_t)n < sizeof(line)) {
        mshell_Write(line);
    }
}
MODUS_SHELL_CMD(stats, demo_Stats, "Show echoed bytes and elapsed time");

/**
 * @brief Read the console only after poll reports input.
 * @param buf Shell input. @param size Buffer capacity in bytes.
 * @return Bytes read, zero if idle or disconnected.
 */
static unsigned console_Read(char *buf, unsigned size)
{
    struct pollfd *port = &s_ports[CONSOLE];
    const short ready = port->revents;
    port->revents = 0;
    if ((ready & POLLIN) == 0) {
        if (ready != 0) {
            port->fd = -1;
        }
        return 0U;
    }
    const ssize_t n = read(port->fd, buf, size);
    if (n > 0) {
        return (unsigned)n;
    }
    if (n == 0 || !uart_Retry()) {
        port->fd = -1; /* A closed stdin must not spin or stop the echo. */
    }
    return 0U;
}

/**
 * @brief Keep Shell and trace output off the UART.
 * @param buf Output bytes. @param size Number of bytes.
 */
static void console_Write(const char *buf, unsigned size)
{
    (void)fwrite(buf, 1U, size, stdout); /* Checked by the main loop. */
}

/**
 * @brief Poll both endpoints in one foreground context.
 * @return MODUS_SUCCESS on requested shutdown, otherwise an error.
 */
static int demo_Run(void)
{
    static const mshell_io_t console = {
        .pfcnRead = console_Read,
        .pfcnWrite = console_Write,
    };
    modus_t app = {0};
    if (!mtime_Init(1000000U)) {
        return MODUS_EIO;
    }
    const int init = modus_Init(&app);
    if (init != MODUS_SUCCESS) {
        return init;
    }
    mshell_SetIO(&console);

    struct pollfd *uart = &s_ports[UART];
    uint8_t rx[CHUNK] = {0};
    while (s_stop == 0) {
        modus_Run();
        if (tEcho.error != MODUS_SUCCESS) {
            return tEcho.error;
        }
        if (fflush(stdout) != 0 || ferror(stdout) != 0) {
            return MODUS_EIO;
        }
        if (s_stop != 0) {
            break;
        }

        /* One outstanding chunk bounds buffering under backpressure. */
        uart->events = tEcho.pending == 0U ? POLLIN : POLLOUT;
        const int ready = poll(s_ports, PORT_COUNT, 100);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            return MODUS_EIO;
        }
        if ((uart->revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
            return MODUS_EIO;
        }
        if ((uart->revents & POLLIN) != 0) {
            const ssize_t n = read(uart->fd, rx, sizeof(rx));
            if (n < 0 && uart_Retry()) {
                continue;
            }
            if (n <= 0) {
                return MODUS_EIO;
            }
            const int result = mbase_MessagePostToRing(
                ECHO_ID, rx, (uint16_t)n);
            if (result != MODUS_SUCCESS) {
                return result;
            }
        }
    }
    return MODUS_SUCCESS;
}

/**
 * @brief Configure raw 9600 8N1 and restore the old settings on exit.
 * @param fd Open nonblocking tty.
 * @return Process exit status.
 */
static int uart_Serve(int fd)
{
    struct termios saved = {0};
    if (tcgetattr(fd, &saved) != 0) {
        perror("tcgetattr");
        return EXIT_FAILURE;
    }
    struct termios raw = saved;
    raw.c_iflag = 0U;
    raw.c_oflag = 0U;
    raw.c_lflag = 0U;
    raw.c_cflag = CS8 | CLOCAL | CREAD;
    raw.c_cc[VMIN] = 1U;
    raw.c_cc[VTIME] = 0U;
    if (cfsetispeed(&raw, B9600) != 0 || cfsetospeed(&raw, B9600) != 0 ||
        tcsetattr(fd, TCSANOW, &raw) != 0) {
        perror("configure tty");
        return EXIT_FAILURE;
    }

    s_ports[UART].fd = fd;
    const int result = demo_Run();
    if (tcsetattr(fd, TCSANOW, &saved) != 0) {
        perror("restore tty");
        return EXIT_FAILURE;
    }
    if (result != MODUS_SUCCESS) {
        (void)fprintf(stderr, "UART demo failed (%d)\n", result);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

/**
 * @brief Require a serial port separate from the local console.
 * @param fd Open tty. @return False on aliasing or inaccessible streams.
 */
static bool uart_Separate(int fd)
{
    struct stat tty = {0};
    /* /dev/tty can alias the controlling terminal with another rdev. */
    if (fstat(fd, &tty) != 0 || tcgetpgrp(fd) >= 0) {
        return false;
    }
    for (int stream = STDIN_FILENO; stream <= STDERR_FILENO; ++stream) {
        struct stat info = {0};
        if (fstat(stream, &info) != 0 ||
            (S_ISCHR(info.st_mode) && tty.st_rdev == info.st_rdev)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Start with an explicit tty. No device is opened by default.
 * @param argc Argument count. @param argv Program and tty path.
 * @return Process exit status.
 */
int main(int argc, char **argv)
{
    if (argc != 2) {
        (void)fprintf(stderr, "Usage: %s <tty>\n", argv[0]);
        return EXIT_FAILURE;
    }
    struct sigaction action = {.sa_handler = demo_Stop};
    if (sigemptyset(&action.sa_mask) != 0 ||
        sigaction(SIGINT, &action, NULL) != 0 ||
        sigaction(SIGTERM, &action, NULL) != 0 ||
        sigaction(SIGHUP, &action, NULL) != 0 ||
        signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        perror("signals");
        return EXIT_FAILURE;
    }

    const int fd = open(argv[1], O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        perror(argv[1]);
        return EXIT_FAILURE;
    }

    if (!uart_Separate(fd)) {
        (void)close(fd);
        (void)fputs("Use a tty separate from the local console\n", stderr);
        return EXIT_FAILURE;
    }
    const int status = uart_Serve(fd);
    if (close(fd) != 0) {
        perror("close");
        return EXIT_FAILURE;
    }
    return status;
}
