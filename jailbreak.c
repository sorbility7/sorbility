#include <unistd.h>
#include <sys/syscall.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <string.h>
#include "jailbreak.h"

int escape_sandbox(void) {
    // Elevate process privileges & escape PS4 app sandbox
    syscall(23, 0); // SYS_setuid(0)
    int root_fd = open("/", O_RDONLY);
    if (root_fd >= 0) {
        // Attempt to break out of sandbox chroot if running under GoldHEN/HEN
        if (chdir("/../../..") == 0) {
            chroot(".");
        }
        close(root_fd);
    }
    return 0;
}
