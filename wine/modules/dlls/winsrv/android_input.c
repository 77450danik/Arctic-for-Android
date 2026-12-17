/*
 * Arctic window server: input from the Android application
 *
 * The application turns the events of its window into struct rit_event and
 * writes them to a local socket (wine/arctic_surface.h).
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */

#if 0
#pragma makedep unix
#endif

#include "config.h"

#include <poll.h>
#include <stdarg.h>
#include <stdlib.h>
#include <time.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "wine/debug.h"
#include "wine/arctic_surface.h"

#include "unixlib.h"

WINE_DEFAULT_DEBUG_CHANNEL(winsrv);

static int host = -1;

static void connect_host(void)
{
    uint32_t who = ARCTIC_HOST_INPUT;

    if ((host = arctic_connect( getenv( "ARCTIC_HOST_SOCKET" ) )) == -1) return;
    if (!arctic_write( host, &who, sizeof(who) )) return;
    close( host );
    host = -1;
}

static NTSTATUS rit_init( void *args )
{
    connect_host();
    return STATUS_SUCCESS;  /* the application may come later */
}

static long long now_ms(void)
{
    struct timespec ts;

    clock_gettime( CLOCK_MONOTONIC, &ts );
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static NTSTATUS rit_read( void *args )
{
    struct rit_read_params *params = args;
    long long deadline = params->timeout_ms == ~0u ? -1 : now_ms() + params->timeout_ms;

    params->count = 0;
    for (;;)
    {
        long long left = deadline < 0 ? 500 : deadline - now_ms();
        struct pollfd pfd;
        int ret;

        if (left <= 0) return STATUS_TIMEOUT;
        if (host == -1) connect_host();
        pfd.fd = host;  /* -1 is ignored: only the wait is left */
        pfd.events = POLLIN;
        pfd.revents = 0;
        ret = poll( &pfd, 1, left > 500 ? 500 : left );
        if (ret < 0 && errno != EINTR) return STATUS_UNSUCCESSFUL;
        if (ret <= 0) continue;
        while (params->count < params->max)
        {
            struct rit_event *event = &params->events[params->count];
            ssize_t size = recv( host, event, sizeof(*event), MSG_DONTWAIT );

            if (size == -1 && (errno == EAGAIN || errno == EINTR)) break;
            if (size <= 0 || (size < (ssize_t)sizeof(*event) &&
                              arctic_read( host, (char *)event + size, sizeof(*event) - size )))
            {
                close( host );
                host = -1;
                break;
            }
            params->count++;
        }
        if (params->count) return STATUS_SUCCESS;
    }
}

const unixlib_entry_t __wine_unix_call_funcs[] =
{
    rit_init,
    rit_read,
};

C_ASSERT( ARRAYSIZE(__wine_unix_call_funcs) == unix_funcs_count );
