// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

namespace f355::snapshot { class Writer; class Reader; }

namespace f355::media {
void mount(const std::string& index);
void present();
void unmount();
void reset(bool hard);
std::uint32_t read(std::uint32_t address);
void write(std::uint32_t address, std::uint32_t value, unsigned width);
void save(snapshot::Writer&);
void load(snapshot::Reader&);
int report(FILE*);
} // namespace f355::media

namespace f355::offline {
// The event fingerprint includes slot numbers. Retire the old device IDs
// in registration order without installing handlers that could run.
enum Slot { lid, drive, cartridge, broadband, modem, count };
void reserve(Slot);
void release(Slot);
void inactiveTimer(snapshot::Reader&);
} // namespace f355::offline
