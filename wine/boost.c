/* boost command [args]: runs the session on the phone's faster cores
 *
 * A window that opens is a thousand short requests between the program and the window server. The scheduler
 * counts each as next to nothing and leaves both on the slowest cores at low clocks, 0.3 ms each. Android
 * grants applications no utilization clamp (EPERM), but a process may choose its cores: all but the slowest
 * kind. It is inherited by what is started here. A phone with one kind of cores keeps them all. */
#define _GNU_SOURCE
#include <sched.h>
#include <stdio.h>
#include <unistd.h>

static long max_freq( int cpu )
{
    char path[96];
    long freq = 0;
    FILE *f;

    snprintf( path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpu );
    if (!(f = fopen( path, "r" ))) return 0;
    if (fscanf( f, "%ld", &freq ) != 1) freq = 0;
    fclose( f );
    return freq;
}

int main( int argc, char **argv )
{
    long freq[64], slowest = 0;
    cpu_set_t fast;

    if (argc < 2) return 2;
    CPU_ZERO( &fast );
    for (int i = 0; i < 64; i++) if ((freq[i] = max_freq( i )) && (!slowest || freq[i] < slowest)) slowest = freq[i];
    for (int i = 0; i < 64; i++) if (freq[i] > slowest) CPU_SET( i, &fast );
    if (CPU_COUNT( &fast ) >= 2 && sched_setaffinity( 0, sizeof(fast), &fast )) perror( "boost: cores" );
    execvp( argv[1], argv + 1 );
    perror( argv[1] );
    return 127;
}
