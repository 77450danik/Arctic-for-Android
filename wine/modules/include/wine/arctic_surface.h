/*
 * Window surfaces on Android: programs, dwm.exe and the host application
 *
 * A window's pixels are shared memory that the program's display driver
 * (winarctic.drv) fills and dwm.exe reads; only its descriptor and a few
 * words about what changed cross a local socket. dwm.exe composes into
 * AHardwareBuffers, which the Android application puts on its Surface.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */

#ifndef __WINE_ARCTIC_SURFACE_H
#define __WINE_ARCTIC_SURFACE_H

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* programs -> dwm.exe, on the socket ARCTIC_DWM_SOCKET */
enum arctic_surface_type
{
    ARCTIC_SURFACE_ATTACH = 1,  /* width, height, flags, with the descriptor of the pixels: BGRA, packed rows */
    ARCTIC_SURFACE_DAMAGE,      /* left, top, right, bottom changed */
    ARCTIC_SURFACE_DETACH,      /* the window shows nothing any more */
    ARCTIC_SURFACE_OPACITY,     /* flags: the window's constant alpha, 0-255 */
    /* on a socket of its own, what the GPU draws in a window (a Vulkan swapchain) */
    ARCTIC_SURFACE_BUFFER,      /* width, height, pad: its AHardwareBuffer format; number flags from now on; its handle follows */
    ARCTIC_SURFACE_FRAME,       /* buffer flags is drawn: left, top, right, bottom of hwnd, a toplevel, show it. dwm.exe
                                 * answers with a buffer's number, 32 bits, once it reads that one no more */
};

#define ARCTIC_SURFACE_BUFFERS 16
#define ARCTIC_SURFACE_BGRA 0x80000000  /* with the format of a buffer: red and blue have changed places in it */

#define ARCTIC_SURFACE_ALPHA 0x1  /* premultiplied alpha; without it the pixels are opaque */
/* with ATTACH and DAMAGE: another process than the window's draws into it (a browser's GPU process into the
 * browser's window); dwm.exe lays what it drew over the pixels of the window's own */
#define ARCTIC_SURFACE_FOREIGN 0x2

struct arctic_surface_msg
{
    uint32_t type, hwnd;
    int32_t  width, height;
    int32_t  left, top, right, bottom;
    uint32_t flags, pad;
};

/* what dwm.exe answers to a new connection, and the application to dwm.exe */
struct arctic_display_info
{
    int32_t width, height, refresh /* mHz */, dpi;
};

/* dwm.exe and csrss.exe -> the application, on ARCTIC_HOST_SOCKET: first who they are */
#define ARCTIC_HOST_DWM   0x006d7764  /* answered with struct arctic_display_info; then come ARCTIC_HOST_BUFFERS handles */
#define ARCTIC_HOST_INPUT 0x00746972  /* from then on the application writes struct rit_event */
#define ARCTIC_HOST_SOUND 0x00646e73  /* from then on 48 kHz stereo float as it is played, one connection for each stream */
#define ARCTIC_HOST_PHONE 0x006e6870  /* a question about the phone, 16 characters; answered with a size, 32 bits, and a text: wine/arctic_phone.h */
#define ARCTIC_HOST_BUFFERS 4
/* a struct rit_event of that type: the display has another size or scale. Every program asks dwm.exe for
 * them: a new connection to ARCTIC_DWM_SOCKET is answered with struct arctic_display_info */
#define ARCTIC_INPUT_DISPLAY 0x100

/* dwm.exe shows a buffer: a struct arctic_surface_msg, its index in hwnd, with a sync file that signals
 * once the frame is drawn, if the GPU still draws it; the application answers each with struct
 * arctic_host_shown once the screen took it */
#define ARCTIC_HOST_SHOW 0x100

struct arctic_host_shown
{
    uint32_t released;  /* the buffer the screen no longer reads, ~0u if none */
    uint32_t latched;   /* when Android took the frame, CLOCK_MONOTONIC in microseconds, the low 32 bits: dwm.exe
                         * keeps its own beat in step with the display's by it */
};

static inline int arctic_connect( const char *path )
{
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    int fd;

    if (!path || strlen( path ) >= sizeof(addr.sun_path)) return -1;
    strcpy( addr.sun_path, path );
    if ((fd = socket( AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0 )) == -1) return -1;
    if (!connect( fd, (struct sockaddr *)&addr, sizeof(addr) )) return fd;
    close( fd );
    return -1;
}

static inline int arctic_write( int fd, const void *data, size_t size )
{
    const char *p = data;

    while (size)
    {
        ssize_t ret = send( fd, p, size, MSG_NOSIGNAL );
        if (ret == -1 && errno == EINTR) continue;
        if (ret <= 0) return -1;
        p += ret;
        size -= ret;
    }
    return 0;
}

static inline int arctic_read( int fd, void *data, size_t size )
{
    char *p = data;

    while (size)
    {
        ssize_t ret = recv( fd, p, size, 0 );
        if (ret == -1 && errno == EINTR) continue;
        if (ret <= 0) return -1;
        p += ret;
        size -= ret;
    }
    return 0;
}

/* a message, with a descriptor unless it is -1 */
static inline int arctic_send_msg( int socket, const struct arctic_surface_msg *msg, int fd )
{
    union { struct cmsghdr align; char buffer[CMSG_SPACE(sizeof(int))]; } control;
    struct iovec iov = { (void *)msg, sizeof(*msg) };
    struct msghdr hdr = { .msg_iov = &iov, .msg_iovlen = 1 };
    ssize_t ret;

    if (fd != -1)
    {
        struct cmsghdr *cmsg;

        memset( &control, 0, sizeof(control) );
        hdr.msg_control = control.buffer;
        hdr.msg_controllen = sizeof(control.buffer);
        cmsg = CMSG_FIRSTHDR( &hdr );
        cmsg->cmsg_level = SOL_SOCKET;
        cmsg->cmsg_type = SCM_RIGHTS;
        cmsg->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy( CMSG_DATA(cmsg), &fd, sizeof(fd) );
    }
    while ((ret = sendmsg( socket, &hdr, MSG_NOSIGNAL )) == -1 && errno == EINTR) {}
    if (ret <= 0) return -1;
    return ret == sizeof(*msg) ? 0 : arctic_write( socket, (const char *)msg + ret, sizeof(*msg) - ret );
}

/* 1: a message (with *fd, -1 if none); 0: none now; -1: the other side is gone */
static inline int arctic_recv_msg( int socket, struct arctic_surface_msg *msg, int *fd )
{
    union { struct cmsghdr align; char buffer[CMSG_SPACE(sizeof(int))]; } control;
    struct iovec iov = { msg, sizeof(*msg) };
    struct msghdr hdr = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = control.buffer, .msg_controllen = sizeof(control.buffer) };
    struct cmsghdr *cmsg;
    ssize_t ret;

    *fd = -1;
    while ((ret = recvmsg( socket, &hdr, MSG_DONTWAIT | MSG_CMSG_CLOEXEC )) == -1 && errno == EINTR) {}
    if (ret == -1) return errno == EAGAIN || errno == EWOULDBLOCK ? 0 : -1;
    if (!ret) return -1;
    if ((cmsg = CMSG_FIRSTHDR( &hdr )) && cmsg->cmsg_level == SOL_SOCKET && cmsg->cmsg_type == SCM_RIGHTS)
        memcpy( fd, CMSG_DATA(cmsg), sizeof(*fd) );
    if (ret < (ssize_t)sizeof(*msg) && arctic_read( socket, (char *)msg + ret, sizeof(*msg) - ret )) return -1;
    return 1;
}

#endif
