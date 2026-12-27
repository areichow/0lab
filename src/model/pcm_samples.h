// SPDX-License-Identifier: MIT
#pragma once
#include "../instrument/pcm.h"
#include <cstdio>
#include <istream>
#include <filesystem>

namespace model {
bool prepare_pcm(instrument::PcmPad&, std::string&, const std::atomic<bool>* cancel = nullptr);
bool write_pcm(FILE*, const instrument::PcmState&, bool portable);
bool read_pcm(std::istream&, instrument::PcmState&, const std::filesystem::path& folder = {}, bool bundle = false);
}
