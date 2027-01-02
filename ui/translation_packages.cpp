#include "translator.hpp"
#include <helix/local_data.hpp>
#include <helix/snapshot_manager.hpp>
#include <curl/curl.h>

#include <array>
#include <fstream>
#include <memory>

namespace local {
namespace fs = std::filesystem;
namespace {
struct File {
    const char *path;
    const char *sha256;
    size_t size;
};
struct Direction {
    const char *pair;
    const char *revision;
    std::array<File, 6> files;
};
#include "translation_pins.inc"

bool belongs(const Direction &direction, TranslationPack pack) {
    const std::string lang = translationCode(pack);
    return direction.pair == lang + "-en" || direction.pair == "en-" + lang;
}

bool complete(const fs::path &directory, const Direction &direction) {
    for (const auto &file : direction.files) {
        std::error_code ec;
        const auto size = fs::file_size(directory / fs::path(file.path).filename(), ec);
        if (ec || size == 0 || (file.size && size != file.size)) return false;
    }
    return true;
}

struct Transfer {
    std::string bytes;
    size_t limit;
    const std::atomic_bool &cancel;
};

void fetch(CURL *curl, const Direction &direction, const File &file, const fs::path &directory,
           const std::atomic_bool &cancel) {
    Transfer transfer{{}, file.size ? file.size : 96 * 1024 * 1024, cancel};
    const std::string url = std::string("https://huggingface.co/Xenova/opus-mt-") + direction.pair +
                            "/resolve/" + direction.revision + "/" + file.path;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, +[](char *data, size_t size, size_t count, void *context) -> size_t {
        auto &target = *static_cast<Transfer *>(context);
        const auto bytes = size * count;
        if (bytes > target.limit - target.bytes.size()) return 0;
        try { target.bytes.append(data, bytes); }
        catch (...) { return 0; }
        return bytes;
    });
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, +[](void *context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
        return static_cast<Transfer *>(context)->cancel.load() ? 1 : 0;
    });
    const auto result = curl_easy_perform(curl);
    if (cancel.load()) throw std::runtime_error("Download cancelled.");
    if (result != CURLE_OK)
        throw std::runtime_error(std::string("Translation download failed: ") + file.path + " (" + curl_easy_strerror(result) + ")");
    if ((file.size && transfer.bytes.size() != file.size) || helix::sha256_hex(transfer.bytes) != file.sha256)
        throw std::runtime_error(std::string("Translation integrity check failed: ") + file.path);
    std::ofstream out(directory / fs::path(file.path).filename(), std::ios::binary);
    out.write(transfer.bytes.data(), static_cast<std::streamsize>(transfer.bytes.size()));
    out.close();
    if (!out) throw std::runtime_error("Cannot save the translation file.");
}
}

fs::path translationStorage() {
    wchar_t path[32768]{};
    const DWORD n = GetEnvironmentVariableW(L"HELIX_TRANSLATION_DIR", path, 32768);
    if (n && n < 32768) return fs::path(path);
    return helix::local_data_dir() / "models" / "translation";
}

bool translationInstalled(TranslationPack pack) {
    const auto root = translationDir(pack);
    if (root.empty()) return false;
    for (const auto &direction : directions) {
        if (belongs(direction, pack) && !complete(root / direction.pair, direction)) return false;
    }
    return true;
}

void downloadTranslation(TranslationPack pack, const std::atomic_bool &cancel) {
    const auto root = translationStorage();
    fs::create_directories(root);
    static const auto curl_init = curl_global_init(CURL_GLOBAL_DEFAULT);
    if (curl_init != CURLE_OK) throw std::runtime_error("Cannot initialize downloads.");
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) throw std::runtime_error("Cannot initialize the translation download.");
    curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl.get(), CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl.get(), CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, 300L);
    curl_easy_setopt(curl.get(), CURLOPT_NOPROGRESS, 0L);
    for (const auto &direction : directions) {
        if (!belongs(direction, pack)) continue;
        const auto destination = root / direction.pair;
        if (complete(destination, direction)) continue;
        if (fs::exists(destination))
            throw std::runtime_error(std::string("Incomplete translation folder: ") + direction.pair);
        const auto staging = root / (std::string(direction.pair) + ".part-" +
                                     std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
        if (!fs::create_directory(staging)) throw std::runtime_error("Cannot create the staging directory.");
        try {
            for (const auto &file : direction.files) fetch(curl.get(), direction, file, staging, cancel);
            if (cancel.load()) throw std::runtime_error("Download cancelled.");
            fs::rename(staging, destination);
        } catch (...) {
            std::error_code ignored;
            fs::remove_all(staging, ignored);
            throw;
        }
    }
}
}
