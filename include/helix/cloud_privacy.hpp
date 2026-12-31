#pragma once
#include <string>
namespace helix {
bool allowed_endpoint(const std::string &url);
std::string safe_headers(const std::string &json);
}
