// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

class Serializer;
class Deserializer;

namespace f355::sound {
void configure(void* window, int volume);
void allocate();
void release();
std::uint8_t* ram();
void init();
void reset(bool hard);
void term();
void startOutput();
void stopOutput();
void beep(int on, int period);
int sampleEvent();
std::uint16_t readChip(std::uint32_t offset, bool byte);
void writeChip(std::uint32_t offset, std::uint16_t value, bool byte);
void enableArm(bool enabled);
void prepareLoad();
void save(Serializer&);
void load(Deserializer&);
} // namespace f355::sound
