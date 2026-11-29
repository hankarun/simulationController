#pragma once

// SHA-256 (FIPS 180-4). Small and dependency-free: used for release files and downloads.

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace simcore {

class Sha256 {
public:
    Sha256();
    void update(const void* data, std::size_t size);
    void update(std::string_view s) { update(s.data(), s.size()); }
    std::string hex();  // finishes the hash; lower-case, 64 characters

private:
    void block(const std::uint8_t* p);
    std::array<std::uint32_t, 8> h_;
    std::array<std::uint8_t, 64> buf_{};
    std::size_t bufLen_ = 0;
    std::uint64_t total_ = 0;
};

std::string sha256(std::string_view data);
// nullopt if the file cannot be read.
std::optional<std::string> sha256File(const std::filesystem::path& file);

} // namespace simcore
