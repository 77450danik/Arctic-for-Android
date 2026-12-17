/*
 * WLAN API: the unix side on Android
 *
 * Android keeps the Wi-Fi itself: what it is connected to is shown, and nothing
 * can be changed from here.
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

#include <stdarg.h>

#include "wine/arctic_phone.h"

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winternl.h"
#include "unixlib.h"

static NTSTATUS unsupported( void *args )
{
    return STATUS_NOT_SUPPORTED;
}

static BOOL read_wifi( struct wlan_unix_interface *info, UINT32 *security )
{
    char *text = arctic_phone_text( "wifi" ), kind[16] = "";

    memset( info, 0, sizeof(*info) );
    if (!text) return FALSE;
    strcpy( info->path, "wlan0" );
    strcpy( info->name, "wlan0" );
    strcpy( info->description, "Wi-Fi" );
    arctic_phone_value( text, "kind", kind, sizeof(kind) );
    info->state = strcmp( kind, "wifi" ) ? WLAN_UNIX_DISCONNECTED : WLAN_UNIX_CONNECTED;
    info->powered = info->station = arctic_phone_number( text, "enabled", info->state == WLAN_UNIX_CONNECTED );
    if (info->state == WLAN_UNIX_CONNECTED)
    {
        /* without the scrcpy server of Arctic the name is not known */
        if (!arctic_phone_value( text, "ssid", info->ssid, sizeof(info->ssid) )) strcpy( info->ssid, "Wi-Fi" );
        /* the application hears of the signal as it changes, the server is asked now and then */
        info->signal = arctic_phone_number( text, "signal", arctic_phone_number( text, "rssi", 0 ) );
    }
    /* WifiInfo.SECURITY_TYPE_*: 0 open, 1 WEP, 3 and 5 enterprise */
    switch (arctic_phone_number( text, "security", 2 ))
    {
    case 0:  *security = WLAN_UNIX_OPEN; break;
    case 1:  *security = WLAN_UNIX_WEP; break;
    case 3:
    case 5:  *security = WLAN_UNIX_8021X; break;
    default: *security = WLAN_UNIX_PSK; break;
    }
    free( text );
    return TRUE;
}

static NTSTATUS wlan_interfaces( void *args )
{
    struct wlan_interfaces_params *params = args;
    UINT32 security;

    params->count = read_wifi( &params->interfaces[0], &security );
    return STATUS_SUCCESS;
}

/* the one in use: the others in range are the phone's business */
static NTSTATUS wlan_networks( void *args )
{
    struct wlan_networks_params *params = args;
    struct wlan_unix_interface info;
    UINT32 security;

    params->count = 0;
    if (!read_wifi( &info, &security ) || info.state != WLAN_UNIX_CONNECTED) return STATUS_SUCCESS;
    memset( &params->networks[0], 0, sizeof(params->networks[0]) );
    strcpy( params->networks[0].ssid, info.ssid );
    params->networks[0].signal = info.signal;
    params->networks[0].security = security;
    params->networks[0].connected = params->networks[0].known = TRUE;
    params->count = 1;
    return STATUS_SUCCESS;
}

/* nothing to wait for */
static NTSTATUS wlan_scan( void *args )
{
    return STATUS_SUCCESS;
}

const unixlib_entry_t __wine_unix_call_funcs[] = { wlan_interfaces, wlan_networks, wlan_scan, unsupported, unsupported, unsupported, unsupported };

C_ASSERT( ARRAYSIZE(__wine_unix_call_funcs) == unix_funcs_count );

#ifdef _WIN64
/* 32-bit programs: pointers of another size */
static NTSTATUS wow64_wlan_interfaces( void *args )
{
    struct { UINT32 interfaces, count; } *params32 = args;
    struct wlan_interfaces_params params = { .interfaces = ULongToPtr( params32->interfaces ) };
    NTSTATUS status = wlan_interfaces( &params );

    params32->count = params.count;
    return status;
}

static NTSTATUS wow64_wlan_networks( void *args )
{
    struct { UINT32 path, networks, count; } *params32 = args;
    struct wlan_networks_params params = { .networks = ULongToPtr( params32->networks ) };
    NTSTATUS status = wlan_networks( &params );

    params32->count = params.count;
    return status;
}

const unixlib_entry_t __wine_unix_call_wow64_funcs[] = { wow64_wlan_interfaces, wow64_wlan_networks, wlan_scan, unsupported, unsupported, unsupported, unsupported };
#endif
