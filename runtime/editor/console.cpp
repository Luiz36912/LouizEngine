#include "console.h"

#include <imgui.h>

#include <algorithm>
#include <mutex>
#include <string_view>
#include <utility>

namespace eng {
namespace {
constexpr size_t kMaxLines = 2000;
}

Console::Console() {
    log::setListener([this](log::Level level, std::string_view text) {
        const std::scoped_lock lock(mutex_);
        incoming_.push_back({level, std::string(text)});
    });
}

Console::~Console() { log::setListener({}); }

void Console::draw() {
    std::vector<Line> arrived;
    {
        const std::scoped_lock lock(mutex_);
        arrived.swap(incoming_);
    }
    for (Line& line : arrived) {
        if (line.level == log::Level::Error) ++errors_;
        lines_.push_back(std::move(line));
    }
    while (lines_.size() > kMaxLines) lines_.pop_front();

    if (ImGui::SmallButton("Limpar")) {
        lines_.clear();
        errors_ = 0;
    }
    ImGui::SameLine();
    ImGui::Checkbox("Só avisos e erros", &onlyProblems_);
    ImGui::Separator();

    if (ImGui::BeginChild("linhas")) {
        std::vector<const Line*> shown;
        for (const Line& line : lines_)
            if (!onlyProblems_ || line.level >= log::Level::Warn) shown.push_back(&line);
        for (const Line* line : shown) {
            const ImVec4 color = line->level == log::Level::Error  ? ImVec4(1, 0.45f, 0.4f, 1)
                                 : line->level == log::Level::Warn ? ImVec4(1, 0.8f, 0.35f, 1)
                                                                   : ImGui::GetStyleColorVec4(ImGuiCol_Text);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(line->text.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }
        if (!arrived.empty() && ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1);
    }
    ImGui::EndChild();
}

} // namespace eng
