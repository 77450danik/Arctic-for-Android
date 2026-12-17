/* Arctic display driver for Android: between its files (LGPL 2.1 or later) */
struct vulkan_driver_funcs;
extern struct client_surface *ARCTIC_CreateClientSurface( HWND hwnd, int format, BOOL raw );
extern UINT ARCTIC_VulkanInit( UINT version, void *handle, const struct vulkan_driver_funcs **funcs );
