#pragma once
#include <texture.hpp>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

struct Artifact {
    struct Picture {
        std::shared_ptr<imgui_window::Texture> texture;
        unsigned width = 0, height = 0;
        std::string error;
    };
    enum Kind { Paragraph, Heading, Code, Quote, Bullet, Rule, Image, Table, Space };
    struct Block {
        Kind kind;
        std::string text;
        int level = 0;
        bool thumb = false;
        std::vector<std::vector<std::string>> rows;
    };
    bool memoryImage = false;
    bool visible = false, source = false, resetScroll = false;
    float width = 0, zoom = 0;
    std::filesystem::path file;
    std::string title, markdown, error;
    std::vector<Block> blocks;
    std::vector<Picture> pictures;
    std::filesystem::path chatRoot;
    static void releaseCache();
    void clear();
    void open(const std::filesystem::path &root, const std::filesystem::path &path);
    void archived(const std::filesystem::path &name, const std::string &data, bool image);
    void chatText(const std::string &text, const std::filesystem::path &root);
    void reply(const std::filesystem::path &root, const std::string &text);
    bool standalone() const {
        return (memoryImage || !file.empty()) && markdown.empty() && !pictures.empty();
    }

  private:
    size_t pixelBudget = 0;
    void parse(const std::filesystem::path &root, bool chat = false);
    void picture(const std::filesystem::path &root, const std::filesystem::path &path, std::string caption,
                 bool thumb = false);
};
