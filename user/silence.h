// SPDX-License-Identifier: MIT
#pragma once
#include <CoreMedia/CoreMedia.h>
#include <objc/objc.h>
#include <stdbool.h>
// Silent sound from this audio source's output (a BWAudioSourceNode) until it is stopped
void coral_silence_start(id node);
void coral_silence_stop(id node);
// Whether it is this one's, and the time of the next packet
bool coral_silence_next(id node,CMTime *at);
