// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../presentation/view.h"
#include <cstdint>
#include <string>
#include <vector>

class Serializer;
class Deserializer;

// Link one implementation. Rendering and device clocks are driven by the
// session. Addresses and sizes are guest bytes unless expressed in packets.
namespace f355::graphics {
using Word = std::uint32_t;
using Byte = std::uint8_t;
void aspect(presentation::View view, bool lookBehind);
void content(const char* path, const std::string& id);
void clearContent();
void allocate();
void release();
Byte* ram();
void init();
void reset(bool hard);
void term();
bool render();
void cancelWait();
bool frame(std::vector<Byte>& rgb, int& width, int& height);
void lcd(unsigned port, Byte* pixels);
void border(Word value);
void notify(const char* message, int milliseconds);
Word read(Word address);
void write(Word address, Word value);
Word readWindow(Word address, unsigned size, bool upper, bool fifo);
void writeWindow(Word address, Word value, unsigned size, bool upper, bool fifo);
void queue(Word address, const Byte* line);
void packets(Word fifo, const Byte* data, Word blocks);
void vertices(const Byte* data, Word blocks);
struct Watch { Word first, last; bool& dirty; };
Watch framebuffer();
int endEvent();
int blankEvent();
void save(Serializer&);
void load(Deserializer&);
} // namespace f355::graphics
