#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace lpk {

std::string md5_hex(std::string_view data);

}  // namespace lpk
