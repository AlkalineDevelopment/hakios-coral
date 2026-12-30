// SPDX-License-Identifier: MIT
#pragma once
#include <CoreVideo/CoreVideo.h>
#include <stdbool.h>
#include <stdint.h>
struct isp;
struct hakios_camera_frame;
// A picture of the frame into a 420f or 420v buffer, in its size. False: nothing was drawn.
bool coral_gpu_draw(const struct isp *isp,const struct hakios_camera_frame *f,const uint8_t *raw,CVPixelBufferRef pb,bool video);
