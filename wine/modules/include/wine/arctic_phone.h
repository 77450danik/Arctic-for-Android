/*
 * What Android does not show to applications, on the Unix side
 *
 * The files of /proc and /sys that tell of the whole machine are closed to an
 * application. The host application asks the scrcpy server, which adb runs and
 * which may read them (windows-arm64/app/src/phone.c): "stat", "diskstats" and
 * "netdev" are /proc's files as they are; "gpu", "wifi", "network" and "storage"
 * are lines of a name and a value. The battery is a directory laid out as the
 * kernel's /sys/class/power_supply.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */

#ifndef __WINE_ARCTIC_PHONE_H
#define __WINE_ARCTIC_PHONE_H

#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>
#include "wine/arctic_surface.h"

/* the answer, to be freed; NULL: there is none, as with a stock scrcpy */
static inline char *arctic_phone_text( const char *question )
{
    struct timeval limit = { 2, 0 };
    uint32_t who = ARCTIC_HOST_PHONE, size = 0;
    char name[16] = { 0 }, *text = NULL;
    int fd;

    if ((fd = arctic_connect( getenv( "ARCTIC_HOST_SOCKET" ) )) == -1) return NULL;
    setsockopt( fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit) );
    memcpy( name, question, strnlen( question, sizeof(name) - 1 ) );
    if (!arctic_write( fd, &who, sizeof(who) ) && !arctic_write( fd, name, sizeof(name) ) &&
        !arctic_read( fd, &size, sizeof(size) ) && size && size < 1024 * 1024 && (text = malloc( size + 1 )))
    {
        if (arctic_read( fd, text, size ))
        {
            free( text );
            text = NULL;
        }
        else text[size] = 0;
    }
    close( fd );
    return text;
}

/* one of /proc's files */
static inline FILE *arctic_phone_file( const char *question )
{
    char *text = arctic_phone_text( question );
    FILE *f;

    if (!text) return NULL;
    if ((f = fmemopen( NULL, strlen( text ) + 1, "w+" )))  /* a copy of its own */
    {
        fputs( text, f );
        rewind( f );
    }
    free( text );
    return f;
}

/* the value of a line "name value", to the end of the line */
static inline int arctic_phone_value( const char *text, const char *name, char *value, size_t size )
{
    size_t len = strlen( name ), n;

    while (text && *text)
    {
        const char *end = text + strcspn( text, "\n" );

        if ((size_t)(end - text) > len && !strncmp( text, name, len ) && text[len] == ' ')
        {
            n = end - text - len - 1;
            if (n >= size) n = size - 1;
            memcpy( value, text + len + 1, n );
            value[n] = 0;
            return 1;
        }
        text = *end ? end + 1 : end;
    }
    return 0;
}

static inline long long arctic_phone_number( const char *text, const char *name, long long missing )
{
    char value[32];
    return arctic_phone_value( text, name, value, sizeof(value) ) ? strtoll( value, NULL, 10 ) : missing;
}

/* the directory of the battery */
static inline const char *arctic_phone_power(void)
{
    static char path[256];
    const char *host = getenv( "ARCTIC_HOST_SOCKET" );
    const char *end;

    if (!path[0] && host && (end = strrchr( host, '/' )))
        snprintf( path, sizeof(path), "%.*s/power", (int)(end - host), host );
    return path;
}

#endif
