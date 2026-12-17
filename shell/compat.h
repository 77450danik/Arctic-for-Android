/* What RosBE's headers and libraries give and this toolchain does not */
#pragma once
#ifndef wcsicmp
#define wcsicmp _wcsicmp
#endif
#ifndef __cplusplus
__WCHAR_TYPE__ *_wcsdup( const __WCHAR_TYPE__ * );
#ifndef wcsdup
#define wcsdup _wcsdup
#endif
#endif
