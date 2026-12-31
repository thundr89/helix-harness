#include "helix/read_tools.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace helix;

void check(bool result, const char* name) {
    if (!result) throw std::runtime_error(name);
}
std::string body(const ToolOutput& out) {
    check(out.ok, out.content.c_str());
    return out.content.substr(out.content.find('\n') + 1);
}
int main() try {
    const auto root = fs::temp_directory_path() /
        ("helix-read-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(fs::create_directory(root), "temp directory");
    const auto path = root / "test.log";
    auto write = [&](const std::string& data) { std::ofstream(path, std::ios::binary) << data; };
    SchemaValidator schema(builtin_helix_tools());
    ReadTools tools(root, {});
    auto read = [&](std::string fields, int limit = 2000) {
        ParsedToolCall call{"test", "read_lines", R"({"path":"test.log",)" + fields + "}"};
        auto v = schema.validate(call);
        if (!v.ok) return ToolOutput{false, v.error, false, {}};
        return tools.execute(call, v.parsed_args, path, limit);
    };
    const std::string tail = R"("mode":"tail",)";
    write("");
    auto empty = read(R"("start":1)");
    check(body(empty).empty() && empty.content.find("eof=true") != std::string::npos, "empty range");
    check(body(read(tail + R"("lines":2)")).empty(), "empty tail");
    write("one\r\nkettő\r\nthree");
    auto range = read(R"("start":2,"end":2)");
    check(body(range) == "L2: kettő\n" && range.content.find("next_start=3") != std::string::npos &&
          range.content.find("eof=false") != std::string::npos && !range.truncated, "inclusive range");
    check(body(read(tail + R"("lines":2)")) == "kettő\r\nthree", "unterminated tail");
    check(body(read(tail + R"("bytes":8)")) == "\r\nthree", "UTF-8 suffix");
    check(!read(tail + R"("before":10)").ok, "UTF-8 cursor");
    check(!read(R"("start":1,"skip_bytes":6)").ok, "cross-line skip");
    check(!read(tail + R"("lines":1,"bytes":2)").ok && !read(tail + R"("start":1)").ok &&
          !read(R"("bytes":10)").ok && !read(tail + R"("lines":201)").ok, "schema");
    write("A\r\nB\r\n\r\n");
    check(body(read(tail + R"("lines":2)")) == "B\r\n\r\n", "blank final line");
    std::ofstream(path, std::ios::app | std::ios::binary) << "C\n";
    check(body(read(tail + R"("lines":1)")) == "C\n", "appended line");
    check(body(read(tail + R"("lines":1,"before":3)")) == "A\r\n", "stable reverse cursor");
    write("class A\nx\nstruct B\n# C\n");
    check(body(read(R"("mode":"outline","start":2,"end":3)")) == "L3: struct B\n", "outline");
    std::string rows;
    for (int i = 0; i < 201; ++i) rows += "a\n";
    write(rows);
    auto page = read(R"("start":1,"end":201)");
    check(page.truncated && page.content.find("truncated=line_limit") != std::string::npos &&
          page.content.find("next_start=201") != std::string::npos && body(page).ends_with("L200: a\n"), "page cap");
    std::string longLine;
    for (int i = 0; i < 1000; ++i) longLine += "ő";
    write(longLine + "\r\nlast");
    std::string recovered;
    for (int i = 0; i < 20; ++i) {
        auto part = read(R"("start":1,"end":1,"skip_bytes":)" + std::to_string(recovered.size()), 128);
        const auto text = body(part);
        check(text.starts_with("L1: ") && text.size() > 5 && part.content.size() <= 448, "bounded page");
        recovered += text.substr(4, text.size() - 5);
        if (!part.truncated) break;
        check(recovered.size() % 2 == 0 &&
              part.content.find("next_start=1 skip_bytes=" + std::to_string(recovered.size())) != std::string::npos, "UTF-8 page");
    }
    check(recovered == longLine, "lossless continuation");
    auto suffix = read(tail + R"("lines":2)", 128);
    check(suffix.truncated && suffix.content.size() <= 448 &&
          suffix.content.find("truncated=budget") != std::string::npos && body(suffix).ends_with("\r\nlast"), "bounded tail");
    write("log\n\xc5");
    check(!read(tail + R"("lines":1)").ok && !read(R"("start":2)").ok, "partial character");
    std::ofstream(path, std::ios::app | std::ios::binary) << "\x91";
    check(body(read(tail + R"("lines":1)")) == "ő", "completed character");
    check(!read(tail + R"("bytes":1)").ok, "no complete character");
    write(std::string(5 * 1024 * 1024, 'x') + "\nend\n");
    check(body(read(tail + R"("lines":1)")) == "end\n", "large prefix");
    check(!read(tail + R"("before":9999999)").ok, "cursor beyond EOF");
    fs::remove(path);
    fs::remove(root);
    std::cout << "TOOL-02 PASS\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
