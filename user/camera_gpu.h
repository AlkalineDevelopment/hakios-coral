// SPDX-License-Identifier: MIT
#pragma once
#include <CoreVideo/CoreVideo.h>
#include <stdbool.h>
#include <stdint.h>
struct isp;
struct hakios_camera_frame;
// Room for the next frame that the GPU reads without a copy, or none: then it is the caller's.
// The same one until a picture is begun from it. Waits for one when the GPU has them all.
uint8_t *coral_gpu_room(size_t bytes);
// The frame into each of these buffers (420f or 420v), in its size. DONE is called later, one
// frame after the other, on a queue of its own. False: nothing is drawn and DONE is not called.
bool coral_gpu_begin(const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw,CVPixelBufferRef const *pictures,unsigned count,
                     void (*done)(void *context,bool drawn),void *context);
// The same for one, and back when it is there
bool coral_gpu_draw(const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw,CVPixelBufferRef picture);
