// SPDX-License-Identifier: MIT
#pragma once
#include "../../instrument/amy_catalog.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace model {
using Dx7Voice = std::array<uint8_t, 155>;
using Dx7Base = std::array<int, AMY_PARAMS>;
constexpr size_t dx7_bank_bytes = 4104;
std::vector<Dx7Voice> read_dx7(const uint8_t* bytes, size_t length);
std::vector<uint8_t> write_dx7(const std::vector<Dx7Voice>& voices);
std::string dx7_name(const Dx7Voice&);
Dx7Base dx7_base(const Dx7Voice&);
Dx7Voice dx7_voice(const Dx7Base&, const std::string& name, const Dx7Voice* original = nullptr);
}
