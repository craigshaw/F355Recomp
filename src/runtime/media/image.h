// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

namespace f355::media {
struct InvalidImage : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct MissingTrack : InvalidImage {
    explicit MissingTrack(const std::string& name)
        : InvalidImage("Missing or linked track file " + name + ". Keep all original tracks beside the GDI or CUE file.") {}
};
struct WrongRelease : InvalidImage {
    using InvalidImage::InvalidImage;
};
// The supported USA disc has one high-density data track. The application
// only reads 2048-byte logical sectors relative to its start (LBA 45000).
struct Image {
    virtual ~Image() = default;
    virtual void read(uint32_t sector, uint32_t count, char* output) = 0;
};
std::unique_ptr<Image> openImage(const std::filesystem::path& source);
} // namespace f355::media
