#pragma once
#include "helix/llm_backend.hpp"
#include <filesystem>
#include <string>
#include <vector>

namespace helix {
struct SkillInfo {
    std::string name, description, source;
    std::filesystem::path file;
};
class Skills {
  public:
    explicit Skills(const std::filesystem::path &workspace);
    Skills(const std::filesystem::path &workspace, const std::filesystem::path &home);
    const std::vector<SkillInfo> &list() const { return entries_; }
    // Only leading $name references are commands. Loaded instructions remain turn-local.
    static bool requested(const std::string &prompt);
    static std::vector<std::string> take_prefix(std::string &prompt);
    bool expand(const std::string &prompt, std::string &expanded, std::string &error) const;

  private:
    std::vector<SkillInfo> entries_;
    std::filesystem::path workspace_;
};
bool check_skill_budget(ILlmBackend &backend, const std::vector<Message> &messages,
                        const std::vector<ToolSchema> &tools, const SamplingParams &sampling,
                        std::string &error);
} // namespace helix
