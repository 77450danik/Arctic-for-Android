/* systrace tid seconds: what a thread of the session waits for in system calls, by call and by path.
 * Runs as the application (tools/systrace.sh); Android has no strace. */
#define _GNU_SOURCE
#include <elf.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ptrace.h>
#include <sys/uio.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static double ms(void) { struct timespec t; clock_gettime( CLOCK_MONOTONIC, &t ); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static const char *name( long n )
{
    switch (n)
    {
    case 5: case 6: case 7: case 8: case 9: case 10: return "xattr";
    case 23: case 24: return "dup"; case 25: return "fcntl"; case 29: return "ioctl"; case 43: case 44: return "statfs";
    case 48: return "access"; case 56: return "openat"; case 57: return "close"; case 61: return "getdents";
    case 62: return "lseek"; case 63: return "read"; case 64: return "write"; case 65: return "readv"; case 66: return "writev";
    case 67: return "pread"; case 73: return "ppoll"; case 78: return "readlink"; case 79: return "fstatat"; case 80: return "fstat";
    case 98: return "futex"; case 113: return "clock"; case 115: return "nanosleep"; case 211: return "sendmsg"; case 212: return "recvmsg";
    case 215: return "munmap"; case 222: return "mmap"; case 226: return "mprotect"; case 233: return "madvise"; case 291: return "statx";
    }
    return "?";
}
int main( int argc, char **argv )
{
    int tid = atoi( argv[1] ), status, in = 0; double end = ms() + atof( argv[2] ) * 1e3, t0 = ms(), start = 0;
    static struct { double t; int n; } sum[512]; char path[400] = ""; long nr = 0, arg0 = 0; int verbose = argc > 3;

    if (ptrace( PTRACE_SEIZE, tid, 0, PTRACE_O_TRACESYSGOOD )) { perror( "seize" ); return 1; }
    ptrace( PTRACE_INTERRUPT, tid, 0, 0 );
    while (ms() < end)
    {
        int sig = 0;
        pid_t got = waitpid( tid, &status, __WALL | WNOHANG );
        if (!got) { usleep( 20 ); continue; }
        if (got < 0 || WIFEXITED( status ) || WIFSIGNALED( status )) break;
        if (WIFSTOPPED( status ) && WSTOPSIG( status ) == (SIGTRAP | 0x80))
        {
            struct user_pt_regs r; struct iovec io = { &r, sizeof(r) };
            ptrace( PTRACE_GETREGSET, tid, (void *)NT_PRSTATUS, &io );
            if (!in)
            {
                long p = 0;
                nr = r.regs[8]; arg0 = r.regs[0]; start = ms(); path[0] = 0;
                if (nr == 56 || nr == 79 || nr == 78 || nr == 48 || nr == 291) p = r.regs[1];
                else if (nr == 5 || nr == 8 || nr == 9 || nr == 43 || nr == 49) p = r.regs[0];
                if (p) { struct iovec l = { path, sizeof(path) - 1 }, m = { (void *)p, sizeof(path) - 1 }; long k = process_vm_readv( tid, &l, 1, &m, 1, 0 );
                         if (k <= 0) { m.iov_len = l.iov_len = 64; k = process_vm_readv( tid, &l, 1, &m, 1, 0 ); } path[k > 0 ? k : 0] = 0; }
            }
            else
            {
                double d = ms() - start;
                if (nr >= 0 && nr < 512) { sum[nr].t += d; sum[nr].n++; }
                if (d > 8 || (verbose && path[0]) || (verbose && d > 2))
                    printf( "%8.1f %7.2f ms %s(%ld) = %ld %s\n", start - t0, d, name( nr ), arg0, (long)r.regs[0], path );
            }
            in = !in;
        }
        else if (WIFSTOPPED( status ) && !(status >> 16)) sig = WSTOPSIG( status );
        ptrace( PTRACE_SYSCALL, tid, 0, sig );
    }
    ptrace( PTRACE_INTERRUPT, tid, 0, 0 ); waitpid( tid, &status, __WALL ); ptrace( PTRACE_DETACH, tid, 0, 0 );
    printf( "--- calls\n" );
    for (int i = 0; i < 512; i++) if (sum[i].t > 1) printf( "%9.1f ms %6d %s (%d)\n", sum[i].t, sum[i].n, name( i ), i );
    return 0;
}
