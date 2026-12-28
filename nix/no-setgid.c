/* TI's installer makes its directories set-group-ID; the Nix sandbox refuses that mode (EPERM). Preloaded: the bits go. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#define PLAIN(mode) ((mode) & 01777)

int chmod(const char *path, mode_t mode) { return syscall(SYS_chmod, path, PLAIN(mode)); }
int fchmod(int fd, mode_t mode) { return syscall(SYS_fchmod, fd, PLAIN(mode)); }
int mkdir(const char *path, mode_t mode) { return syscall(SYS_mkdir, path, PLAIN(mode)); }
