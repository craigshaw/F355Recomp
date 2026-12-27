// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "profile.h"

namespace f355::app {
// Options -> Game Settings. This is independent of the car setup filename
// and the launcher's filesystem key. Only the US release is mapped.
struct DriverName {
    std::string name, country;
    static inline const std::string countries[] = {"US", "CA", "MX", "--"};
    static constexpr size_t limit = 12;

    static bool supported(const std::string& label) {
        return label.size() <= limit &&
               label.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == std::string::npos;
    }
};

class PlayerData {
    static constexpr size_t text = 0x380, size = 768;
    static constexpr size_t name = 0x24, country = 0x31, code = 0x34;
    static constexpr auto& countries = DriverName::countries;
    std::string alphabet;
    using Record = std::array<Byte, size>;

    Record decode(const File& player) const {
        // The VMU contains an HTML form. Only its fixed 1024-byte field is
        // data. Do not render the document or submit the form.
        require(player.payload.size() == 3456, "Missing or unexpected F355 player file");
        Record raw{};
        auto p = player.payload.begin() + text;
        for (size_t i = 0; i < size; i += 3) {
            unsigned bits = 0;
            for (int j = 0; j < 4; ++j) {
                auto n = alphabet.find(char(*p++));
                require(n < 64, "Invalid player data character");
                bits = bits * 64 + unsigned(n);
            }
            raw[i] = Byte(bits >> 16);
            raw[i+1] = Byte(bits >> 8);
            raw[i+2] = Byte(bits);
        }
        require(cardCrc(raw.data(), 0x2f0) == le16(&raw[0x2fe]), "F355 player checksum failed");
        require(raw[code] && raw[code] <= std::size(countries) && !raw[country+2] &&
                std::equal(raw.begin()+country, raw.begin()+country+2, countries[raw[code]-1].begin()),
                "Unknown F355 country code");
        return raw;
    }

public:
    // The caller supplies the Base64 alphabet from the verified USA 1ST_READ.BIN.
    explicit PlayerData(const std::string& table) : alphabet(table) {
        auto sorted = table;
        std::sort(sorted.begin(), sorted.end());
        require(sorted == "+/0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz",
                "Invalid F355 player character table");
    }

    DriverName read(const File& player) const {
        auto raw = decode(player);
        std::string label(raw.begin()+name, raw.begin()+name+DriverName::limit);
        label.erase(label.find_last_not_of(' ') + 1);
        return {label, countries[raw[code]-1]};
    }

    // Start with a fixed offline ID and an empty US driver. The form and its
    // encoding table come from the same verified MK-0100 executable.
    Bytes initial(const std::string& program) const {
        Record raw{};
        constexpr char identity[] = "AAA-FFFFFFFFFFFF000101000000000";
        std::copy_n(identity, 31, raw.begin());
        std::fill_n(raw.begin() + 32, 3, '-');
        Bytes payload(3456);
        std::copy_n(program.begin() + 0x1569d4, text - 64, payload.begin() + 64);
        std::copy_n(program.begin() + 0x157114, 165, payload.begin() + text + 1024);
        encode(payload, raw, {"", "US"});
        return payload;
    }

    void put(Image& card, const DriverName& driver) const {
        auto player = inspect(card).player;
        encode(player.payload, decode(player), driver);
        updatePayload(card, player);
    }

private:
    void encode(Bytes& payload, Record raw, const DriverName& driver) const {
        const auto choice = std::find(std::begin(countries), std::end(countries), driver.country);
        require(choice != std::end(countries) && DriverName::supported(driver.name),
                "Unsupported F355 driver name or country");
        std::fill_n(raw.begin()+name, DriverName::limit, ' ');
        std::copy(driver.name.begin(), driver.name.end(), raw.begin()+name);
        std::copy(driver.country.begin(), driver.country.end(), raw.begin()+country);
        raw[code] = Byte(choice - countries + 1);
        const auto crc = cardCrc(raw.data(), 0x2f0);
        raw[0x2fe] = Byte(crc);
        raw[0x2ff] = Byte(crc >> 8);
        auto p = payload.begin() + text;
        for (size_t i = 0; i < size; i += 3) {
            unsigned bits = (raw[i] << 16) | (raw[i+1] << 8) | raw[i+2];
            for (int shift : {18, 12, 6, 0}) *p++ = Byte(alphabet[(bits >> shift) & 63]);
        }
    }
};
} // namespace f355::app
