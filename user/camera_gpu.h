// SPDX-License-Identifier: MIT
#pragma once
#include <CoreVideo/CoreVideo.h>
#include <stdbool.h>
#include <stdint.h>
struct isp;
struct hakios_camera_frame;
// The frame into each of these buffers (420f or 420v), in its size. RAW is copied first and the
// caller's again; with two frames on their way this waits for one. DONE is called later, one
// frame after the other, on a queue of its own. False: nothing is drawn and DONE is not called.
bool coral_gpu_begin(const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw,CVPixelBufferRef const *pictures,unsigned count,
                     void (*done)(void *context,bool drawn),void *context);
// Until there is room for a frame. Before one is read, or it would be old by the time it is drawn
void coral_gpu_wait(void);
// A part of one such buffer (x, y, width, height in pixels), turned clockwise by quarters and then
// mirrored, into the whole of another. Back when it is there
bool coral_gpu_scale(CVPixelBufferRef from,CVPixelBufferRef to,const float crop[4],unsigned quarters,bool across,bool down);
// The same for one, and back when it is there
bool coral_gpu_draw(const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw,CVPixelBufferRef picture);
