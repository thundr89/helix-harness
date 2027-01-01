#include "catalog.hpp"
extern "C" __declspec(dllexport) const char *const *helix_catalog_v1(size_t count) {
    const auto &data = helix::i18n::detail::HELIX_CATALOG;
    return count == data.size() ? data.data() : nullptr;
}
