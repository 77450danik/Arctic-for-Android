/* Arctic for Android: the desktop straight into scrcpy's video encoder (encoder.c) */
#ifndef ARCTIC_ENCODER_H
#define ARCTIC_ENCODER_H

#include <android/hardware_buffer.h>
#include <android/native_window.h>

#define ENCODER_BUFFERS 4

int  encoder_open( ANativeWindow *window, AHardwareBuffer **buffers, int count );
int  encoder_draw( int index, int fence );
void encoder_close(void);

#endif
