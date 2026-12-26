// Linux-only private museum launcher. Unreal's trace control port has no role
// in a single-player Pixel Streaming worker. Keep outgoing TCP, UDP and the
// CUDA driver's local Unix sockets. Fail closed on older Landlock ABIs.
#define _GNU_SOURCE
#include <linux/landlock.h>
#include <signal.h>
#include <stdio.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc < 2) return 64;
    // A lost producer must not leave a renderer consuming the GPU.
    pid_t supervisor = getppid();
    if (supervisor <= 1 || prctl(PR_SET_PDEATHSIG, SIGTERM) != 0 ||
        getppid() != supervisor) return 1;
    const struct landlock_ruleset_attr rules = {
        .handled_access_net = LANDLOCK_ACCESS_NET_BIND_TCP
    };
    int fd = syscall(SYS_landlock_create_ruleset, &rules, sizeof rules, 0);
    if (fd < 0 || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 ||
        syscall(SYS_landlock_restrict_self, fd, 0) < 0)
    {
        perror("Cannot restrict inbound TCP");
        return 1;
    }
    close(fd);
    execvp(argv[1], argv + 1);
    perror("Failed to start Unreal");
    return 1;
}
