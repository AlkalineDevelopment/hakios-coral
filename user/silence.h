// SPDX-License-Identifier: MIT
#pragma once
#include <objc/objc.h>
// Silent sound from this audio source's output (a BWAudioSourceNode) until it is stopped
void coral_silence_start(id node);
void coral_silence_stop(id node);
