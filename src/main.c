#include "slot.h"
#include "release.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/magic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/wait.h>
#include <unistd.h>

static void fail(const char *message)
{
    fprintf(stderr, "OpenWrt installer refused: %s\n", message);
    exit(EXIT_FAILURE);
}

// Run only fixed binaries. Capture a bounded, single-line reply without a shell.
static bool run(int input, const char *expect, char *const argv[])
{
    int pipefd[2], status;
    char out[1024];
    if (pipe2(pipefd, O_CLOEXEC))
        fail("pipe");
    pid_t child = fork();
    if (child < 0)
        fail("fork");
    if (!child) {
        if (dup2(pipefd[1], STDOUT_FILENO) < 0 ||
            (input >= 0 && dup2(input, STDIN_FILENO) < 0))
            _exit(125);
        close(pipefd[0]);
        close(pipefd[1]);
        execv(argv[0], argv);
        _exit(126);
    }
    close(pipefd[1]);
    size_t used = 0;
    while (used < sizeof(out)) {
        ssize_t n = read(pipefd[0], out + used, sizeof(out) - used);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            fail("reading subprocess output");
        if (!n)
            break;
        used += (size_t)n;
    }
    close(pipefd[0]);
    while (waitpid(child, &status, 0) < 0)
        if (errno != EINTR)
            fail("waitpid");
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
           (!expect || (used == strlen(expect) && !memcmp(out, expect, used)));
}

static void check_platform(void)
{
    char *platform[] = {"/bin/onie-sysinfo", "-p", NULL};
    char *loader[] = {"/bin/onie-sysinfo", "-l", NULL};
    if (!run(-1, "arm64-bananapi_bpi_r3-r0\n", platform) ||
        !run(-1, "u-boot\n", loader))
        fail("expected arm64-bananapi_bpi_r3-r0 with U-Boot");
    char compatible[128];
    int fd = open("/proc/device-tree/compatible", O_RDONLY | O_CLOEXEC);
    ssize_t n = fd < 0 ? -1 : read(fd, compatible, sizeof(compatible));
    if (n < (ssize_t)sizeof("bananapi,bpi-r3") ||
        memcmp(compatible, "bananapi,bpi-r3", sizeof("bananapi,bpi-r3")))
        fail("unexpected device tree");
    close(fd);
}

static unsigned char *payload(void)
{
    int fd = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
    if (fd < 0 || lseek(fd, -(off_t)FIT_SIZE, SEEK_END) <= 0)
        fail("short installer");
    char *sha[] = {"/usr/bin/sha256sum", NULL};
    if (!run(fd, DIGEST "  -\n", sha))
        fail("wrong FIT SHA-256");
    if (lseek(fd, -(off_t)FIT_SIZE, SEEK_END) <= 0)
        fail("cannot seek FIT");
    unsigned char *data = malloc(FIT_SIZE);
    if (!data)
        fail("out of memory");
    for (size_t pos = 0; pos < FIT_SIZE;) {
        ssize_t n = read(fd, data + pos, FIT_SIZE - pos);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            fail("incomplete FIT");
        pos += (size_t)n;
    }
    close(fd);
    return data;
}

static void ram_test(const unsigned char *data)
{
    char dir[] = "/tmp/openwrt-onie.XXXXXX";
    char path[128];
    struct statfs fs;
    if (statfs("/tmp", &fs) || fs.f_type != TMPFS_MAGIC || !mkdtemp(dir))
        fail("RAM test requires a private directory on tmpfs");
    snprintf(path, sizeof(path), "%s/production", dir);
    int fd = open(path, O_CREAT | O_EXCL | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0 || fstatfs(fd, &fs) || fs.f_type != TMPFS_MAGIC ||
        ftruncate(fd, SLOT_MIN) || !install_fit(fd, SLOT_MIN, data, FIT_SIZE))
        fail("RAM slot write or readback failed");
    if (close(fd))
        fail("RAM slot close");
    printf("RAM_TEST_OK version=%s bytes=%u sha256=%s\n", VERSION, FIT_SIZE, DIGEST);
    printf("RAM_SLOT=%s\n", path);
}

#ifdef PROVISIONED
static void persistent(const unsigned char *data)
{
    uint64_t capacity, start;
    int fd = open_slot(&capacity, &start);
    if (fd < 0)
        fail("no enrolled blank production slot");
    char *get[] = {"/usr/sbin/fw_printenv", "-n", "nos_bootcmd", NULL};
    if (!run(-1, "run onie_bootcmd\n", get))
        fail("expected factory ONIE fallback");
    char command[384], expected[386];
    if (!boot_command(command, sizeof(command), FIT_SIZE, start))
        fail("boot command");
    if (!install_fit(fd, capacity, data, FIT_SIZE) || close(fd))
        fail("blank-slot, write or readback check failed");
    char *set[] = {"/usr/sbin/fw_setenv", "nos_bootcmd", command, NULL};
    snprintf(expected, sizeof(expected), "%s\n", command);
    if (!run(-1, NULL, set) || !run(-1, expected, get))
        fail("activation uncertain, inspect U-Boot before rebooting");
    puts("OpenWrt " VERSION " installed and nos_bootcmd verified");
}
#endif

int main(int argc, char **argv)
{
    bool ram = argc == 2 && !strcmp(argv[1], "--ram-test");
    bool verify = argc == 2 && !strcmp(argv[1], "--verify");
    if (argc != 1 && !ram && !verify)
        fail("invalid arguments");
    if ((ram || verify) && getenv("onie_exec_url"))
        fail("invoke diagnostic modes directly, outside ONIE discovery");
    if (verify) {
        free(payload());
        puts("Verified OpenWrt " VERSION " FIT " DIGEST);
        return 0;
    }
    if (getuid() != 0 || geteuid() != 0)
        fail("requires ONIE root");
    check_platform();
    if (ram) {
        unsigned char *data = payload();
        ram_test(data);
        free(data);
        return 0;
    }
#ifdef PROVISIONED
    unsigned char *data = payload();
    persistent(data);
    free(data);
    return 0;
#else
    fail("RAM-only package, no persistent target");
    return 1;
#endif
}
