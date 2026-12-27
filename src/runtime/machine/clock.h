// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "types.h"

using sh4_sched_callback = int(int, int, int, void*);
int sh4_sched_register(int tag, sh4_sched_callback*, void* arg = nullptr);
void sh4_sched_unregister(int id);
void sh4_sched_request(int id, int cycles);
bool sh4_sched_is_scheduled(int id);
void sh4_sched_tick(int cycles);
void sh4_sched_reset(bool hard);
void sh4_sched_ffts();
u64 sh4_sched_now64();
void sh4_sched_serialize(Serializer&);
void sh4_sched_serialize(Serializer&, int);
void sh4_sched_deserialize(Deserializer&);
void sh4_sched_deserialize(Deserializer&, int);
