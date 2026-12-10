// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/sd_storage.hpp"
#include "boards/t12/model_conversion.hpp"

#include <cstdio>
#include <fstream>
#include <vector>

namespace {
namespace models = coretx::firmware::models;
using Sd = coretx::firmware::SdStorage;

int failure(const char* const message) {
    std::fprintf(stderr, "%s\n", message);
    return 1;
}

constexpr std::size_t file_size(const std::size_t bytes) {
    return (1 + bytes / Sd::page_size) * Sd::sector_size;
}
} // namespace

int main(const int argc, char** argv) {
    if (argc != 3) {
        return failure(
            "Usage: coretx-t12-convert-storage <v28 CORETX.BIN or EEPROM dump> <new image>");
    }
    std::ifstream in{argv[1], std::ios::binary | std::ios::ate};
    const auto length = in.tellg();
    const bool sd = length == file_size(models::legacy_memory_size);
    if (!sd && length != models::memory_size) {
        return failure("Expected a v28 CORETX.BIN or a complete 32 KiB EEPROM dump");
    }
    std::vector<std::uint8_t> file(static_cast<std::size_t>(length));
    if (!in.seekg(0).read(reinterpret_cast<char*>(file.data()),
                          static_cast<std::streamsize>(file.size()))) {
        return failure("Cannot read input image");
    }
    std::vector<std::uint8_t> source;
    if (sd) {
        if (!std::ranges::equal(Sd::legacy_signature,
                                std::span{file}.first(Sd::legacy_signature.size()))) {
            return failure("Invalid v28 SD storage signature");
        }
        source.resize(models::legacy_memory_size);
        for (std::size_t i{0}; i < source.size(); i += Sd::page_size) {
            std::ranges::copy(std::span{file}.subspan(file_size(i), Sd::page_size),
                              source.data() + i);
        }
    } else {
        source = std::move(file);
    }
    std::vector<std::uint8_t> target(models::memory_size);
    if (const auto* error = coretx::t12::model_conversion::convert(source, target)) {
        return failure(error);
    }
    if (sd) {
        file.assign(file_size(target.size()), 0xFF);
        std::ranges::copy(Sd::signature, file.begin());
        for (std::size_t i{0}; i < target.size(); i += Sd::page_size) {
            std::ranges::copy(std::span{target}.subspan(i, Sd::page_size),
                              file.data() + file_size(i));
        }
    } else {
        file = std::move(target);
    }
    auto* out = std::fopen(argv[2], "wbx");
    if (!out) {
        std::perror("Cannot create output image (must not exist)");
        return 1;
    }
    const auto written = std::fwrite(file.data(), 1, file.size(), out);
    if (std::fclose(out) != 0 || written != file.size()) {
        return failure("Cannot write complete output; do not use the incomplete image");
    }
    return 0;
}
