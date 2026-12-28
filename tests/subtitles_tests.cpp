#include "check.h"

#include <engine/core/file.h>
#include <engine/subtitles/library.h>
#include <engine/subtitles/subtitles.h>

#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace eng;
namespace fs = std::filesystem;

namespace {

void parsing() {
    const std::vector<Subtitle> read = parseSubtitles("\xEF\xBB\xBF"
                                                      "1\r\n00:00:01,500 --> 00:00:03,000\r\n<i>Olá</i>, {\\an8}mundo\r\n10 > 5 < 7\r\n\r\n"
                                                      "2\r\n01:02:03.25 --> 01:02:04 X1:10\r\n- Sim.\r\n\r\n"
                                                      "05:00 --> 05:02\nSem número\n\n\n"
                                                      "4\n00:06:00,000 --> 00:06:01,000\n\n");
    CHECK(read.size() == 3); // a vazia não conta
    CHECK(read[0].start == 1.5 && read[0].end == 3 && read[0].text == "Olá, mundo\n10 > 5 < 7");
    CHECK(std::abs(read[1].start - 3723.25) < 1e-6 && read[1].end == 3724 && read[1].text == "- Sim.");
    CHECK(read[2].start == 300 && read[2].text == "Sem número");
    CHECK(parseSubtitles("").empty() && parseSubtitles("\n\n").empty());

    const auto error = [](std::string_view text) {
        try {
            parseSubtitles(text);
        } catch (const std::runtime_error& problem) {
            return std::string(problem.what());
        }
        return std::string();
    };
    CHECK(error("1\n00:00:01 -> 00:00:02\nOi").starts_with("linha 2"));
    CHECK(error("1\n00:00:0a,0 --> 00:00:02\nOi").starts_with("linha 2"));
    CHECK(error("1\n5 --> 6\nOi").starts_with("linha 2"));
    CHECK(error("\n1\n00:00:03,000 --> 00:00:02,000\nOi").starts_with("linha 3"));
    CHECK(!error("99999999999:00 --> 00:01\n").empty());
}

void library() {
    const fs::path folder = fs::absolute("subtitles_tests_files");
    fs::remove_all(folder);
    fs::create_directories(folder / "falas");
    const auto write = [&](const char* name, const char* text) { writeTextFile(folder / "falas" / name, std::string("00:01 --> 00:02\n") + text); };
    write("ana.srt", "padrão");
    write("ana.en.srt", "english");
    writeTextFile(folder / "falas" / "ruim.srt", "nada disso");

    SubtitleLibrary library(folder);
    const auto text = [&](std::string_view asset) {
        const std::vector<Subtitle>* found = library.of(asset);
        return found == nullptr ? std::string("-") : found->front().text;
    };
    CHECK(text("falas/ana.wav") == "padrão" && text("falas/nada.wav") == "-" && text("falas/ruim.wav") == "-");
    library.setLanguage("en");
    CHECK(text("falas/ana.wav") == "english");
    library.setLanguage("fr");
    CHECK(library.language() == "fr" && text("falas/ana.wav") == "padrão");
    library.setLanguage("../x");
    CHECK(library.language().empty() && text("../fora.wav") == "-");
    fs::remove_all(folder);
}

} // namespace

int main() {
    parsing();
    library();
    return testResult();
}
