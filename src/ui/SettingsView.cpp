#include "ui/Locale.h"
#include "ui/Views.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "app/App.h"
#include "app/Theme.h"
#include "cloud/Miot.h"

namespace xv {
namespace {

// Sizes are in multiples of the font size, so the page scales with it.
float em() {
    return ImGui::GetFontSize();
}

// The settings stay in a column this wide however wide the window is, so a
// label and its control are never a screen apart.
float contentWidth() {
    return std::min(ImGui::GetContentRegionAvail().x, em() * 46.0f);
}

int enumIndex(const MiotProperty& property, int value) {
    for (size_t i = 0; i < property.options.size(); ++i) {
        if (property.options[i].value == value) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// How the last change made from a row or button went, said beside it.
enum class RowState { None, Saving, Saved, Failed };

RowState rowState(const CameraStream& stream, std::string_view key, CameraStream::MiotOp op) {
    if (stream.miotOp != op || stream.miotOpKey != key) {
        return RowState::None;
    }
    if (stream.miotTask.busy()) {
        return RowState::Saving;
    }
    if (!stream.miotOpError.empty()) {
        return RowState::Failed;
    }
    return std::chrono::steady_clock::now() - stream.miotOpFinished < std::chrono::seconds(3)
               ? RowState::Saved
               : RowState::None;
}

void drawRowState(const CameraStream& stream, RowState state) {
    switch (state) {
    case RowState::None:
        break;
    case RowState::Saving:
        ImGui::TextColored(theme::kMuted, "%s", i18n::tr("Saving..."));
        break;
    case RowState::Saved:
        ImGui::TextColored(theme::kLive, "%s", i18n::tr("Saved"));
        break;
    case RowState::Failed:
        ImGui::PushStyleColor(ImGuiCol_Text, theme::kFailed);
        ImGui::TextWrapped("%s: %s", i18n::tr("Not applied"), stream.miotOpError.c_str());
        ImGui::PopStyleColor();
        break;
    }
}

// "HH:MM" as hours and minutes, or nothing if it is not a time of day.
std::optional<std::pair<int, int>> parseTime(const std::string& text) {
    const size_t colon = text.find(':');
    if (colon == std::string::npos) {
        return std::nullopt;
    }
    int hours = -1;
    int minutes = -1;
    const char* end = text.data() + text.size();
    const auto [hoursEnd, hoursError] = std::from_chars(text.data(), text.data() + colon, hours);
    const auto [minutesEnd, minutesError] = std::from_chars(text.data() + colon + 1, end, minutes);
    if (hoursError != std::errc{} || minutesError != std::errc{} || hoursEnd != text.data() + colon ||
        minutesEnd != end || hours < 0 || hours > 23 || minutes < 0 || minutes > 59) {
        return std::nullopt;
    }
    return std::pair{hours, minutes};
}

// Two lists, hours and minutes, written as soon as either is picked.
void drawTime(App& app, CameraStream& stream, const MiotProperty& property, const MiotValue& current) {
    const std::optional<std::pair<int, int>> time = parseTime(current.asString());
    const int hours = time ? time->first : 0;
    const int minutes = time ? time->second : 0;

    const float colon = ImGui::CalcTextSize(":").x + ImGui::GetStyle().ItemSpacing.x * 2.0f;
    const float each = std::max(em() * 3.0f, (ImGui::GetContentRegionAvail().x - colon) * 0.5f);

    const auto pick = [&](const char* id, int value, int count, auto&& toTime) {
        ImGui::SetNextItemWidth(each);
        if (ImGui::BeginCombo(id, std::format("{:02}", value).c_str())) {
            for (int i = 0; i < count; ++i) {
                const bool selected = i == value;
                if (ImGui::Selectable(std::format("{:02}", i).c_str(), selected) && !selected) {
                    app.writeSetting(stream, property, Json(toTime(i)));
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
    };

    pick("##hours", hours, 24, [&](int h) { return std::format("{:02}:{:02}", h, minutes); });
    ImGui::SameLine();
    ImGui::TextUnformatted(":");
    ImGui::SameLine();
    pick("##minutes", minutes, 60, [&](int m) { return std::format("{:02}:{:02}", hours, m); });
}

// A 0 to 100 level as a bar, red once it is low.
void drawPercent(int value) {
    const int level = std::clamp(value, 0, 100);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, level <= 20 ? theme::kFailed : theme::kLive);
    ImGui::ProgressBar(static_cast<float>(level) / 100.0f, ImVec2(-FLT_MIN, 0),
                       std::format("{}%", level).c_str());
    ImGui::PopStyleColor();
}

void drawProperty(App& app, CameraStream& stream, const MiotProperty& property,
                  const MiotValue& current) {
    ImGui::PushID(property.key);

    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(i18n::tr(property.label));
    if (property.help != nullptr) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::kMuted);
        ImGui::TextWrapped("%s", i18n::tr(property.help));
        ImGui::PopStyleColor();
    }

    ImGui::TableSetColumnIndex(1);
    ImGui::SetNextItemWidth(-FLT_MIN);

    const RowState state = rowState(stream, property.key, CameraStream::MiotOp::Write);
    ImGui::BeginDisabled(property.writable && stream.miotTask.busy());

    switch (property.type) {
    case MiotType::Bool: {
        if (!property.writable) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(i18n::tr(current.asBool() ? "On" : "Off"));
            break;
        }
        bool value = current.asBool();
        if (ImGui::Checkbox("##value", &value)) {
            app.writeSetting(stream, property, Json(value));
        }
        if (state != RowState::None && state != RowState::Failed) {
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            drawRowState(stream, state);
        }
        break;
    }

    case MiotType::Enum: {
        const int index = enumIndex(property, current.asInt());
        const char* shown = index >= 0 ? property.options[static_cast<size_t>(index)].label : "Unknown";
        if (!property.writable) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(i18n::tr(shown));
            break;
        }
        if (ImGui::BeginCombo("##value", i18n::tr(shown))) {
            for (const auto& option : property.options) {
                const bool selected = option.value == current.asInt();
                if (ImGui::Selectable(i18n::tr(option.label), selected) && !selected) {
                    app.writeSetting(stream, property, Json(option.value));
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        break;
    }

    case MiotType::Int: {
        int value = current.asInt();
        if (property.unit == MiotUnit::Percent) {
            drawPercent(value);
        } else if (!property.writable) {
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%d", value);
        } else if (property.maximum > property.minimum) {
            // Committing on release rather than on drag keeps a slider from
            // firing a cloud call for every pixel of movement.
            if (ImGui::SliderInt("##value", &value, property.minimum, property.maximum) &&
                ImGui::IsItemDeactivatedAfterEdit()) {
                app.writeSetting(stream, property, Json(value));
            }
        } else {
            if (ImGui::InputInt("##value", &value) && ImGui::IsItemDeactivatedAfterEdit()) {
                app.writeSetting(stream, property, Json(value));
            }
        }
        break;
    }

    case MiotType::String: {
        const std::string text = current.asString();
        if (!property.writable) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(text.empty() ? "-" : text.c_str());
            break;
        }
        std::array<char, 256> buffer{};
        std::snprintf(buffer.data(), buffer.size(), "%s", text.c_str());
        if (ImGui::InputText("##value", buffer.data(), buffer.size(),
                             ImGuiInputTextFlags_EnterReturnsTrue)) {
            app.writeSetting(stream, property, Json(std::string(buffer.data())));
        }
        break;
    }

    case MiotType::Time:
        if (!property.writable) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(current.asString().c_str());
            break;
        }
        drawTime(app, stream, property, current);
        break;
    }

    // A checkbox has room for the state beside it; everything else says it
    // underneath, as does a failure, which can be long.
    if (property.type != MiotType::Bool || state == RowState::Failed) {
        drawRowState(stream, state);
    }

    ImGui::EndDisabled();
    ImGui::PopID();
}

// The card's space as a bar. Returns true when it was drawn, in which case the
// raw size rows it was worked out from are left out of the list.
bool drawStorageSummary(const CameraStream& stream) {
    const MiotProperty* totalProperty = findCameraProperty(stream.config.model, "sd-total");
    const MiotProperty* freeProperty = findCameraProperty(stream.config.model, "sd-free");
    if (totalProperty == nullptr || freeProperty == nullptr || !stream.miot) {
        return false;
    }

    const std::optional<MiotValue> total =
        stream.miot->find(totalProperty->siid, totalProperty->piid);
    const std::optional<MiotValue> freeSpace =
        stream.miot->find(freeProperty->siid, freeProperty->piid);
    if (!total.has_value() || !total->present || total->asInt() <= 0) {
        return false;
    }

    const auto totalUnit = totalProperty->unit == MiotUnit::Bytes ? 1ull : 1024ull;
    const auto freeUnit = freeProperty->unit == MiotUnit::Bytes ? 1ull : 1024ull;
    const auto totalBytes = static_cast<unsigned long long>(total->asInt()) * totalUnit;
    const auto freeBytes = freeSpace.has_value() && freeSpace->present
                               ? static_cast<unsigned long long>(freeSpace->asInt()) * freeUnit
                               : 0ull;
    const unsigned long long usedBytes = totalBytes > freeBytes ? totalBytes - freeBytes : 0ull;
    const float used = static_cast<float>(usedBytes) / static_cast<float>(totalBytes);

    ImGui::SeparatorText(i18n::tr("SD card"));
    char text[128];
    std::snprintf(text, sizeof text, i18n::tr("%s used of %s"), ui::humanBytes(usedBytes).c_str(),
                  ui::humanBytes(totalBytes).c_str());
    ImGui::ProgressBar(std::clamp(used, 0.0f, 1.0f), ImVec2(-FLT_MIN, 0), text);
    ImGui::Dummy(ImVec2(0, em() * 0.6f));
    return true;
}

bool isStorageSize(std::string_view key) {
    return key == "sd-total" || key == "sd-free" || key == "sd-used";
}

void drawActions(App& app, CameraStream& stream) {
    const std::vector<MiotAction>& actions = cameraActions(stream.config.model);
    if (actions.empty()) {
        return;
    }
    ImGui::SeparatorText(i18n::tr("Actions"));

    const bool busy = stream.miotTask.busy();
    const float buttonWidth = em() * 14.0f;
    const float wrapAt = ImGui::GetCursorPosX() + contentWidth();

    for (const auto& action : actions) {
        ImGui::PushID(action.key);

        ImGui::BeginDisabled(busy);
        if (action.destructive) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.42f, 0.16f, 0.16f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.55f, 0.20f, 0.20f, 1.0f));
        }

        if (ImGui::Button(i18n::tr(action.label), ImVec2(buttonWidth, 0))) {
            if (action.destructive) {
                ImGui::OpenPopup("##confirm");
            } else {
                app.invokeAction(stream, action);
            }
        }

        if (action.destructive) {
            ImGui::PopStyleColor(2);
        }
        ImGui::EndDisabled();

        if (action.help != nullptr) {
            ImGui::SameLine();
            ImGui::PushTextWrapPos(wrapAt);
            ImGui::TextColored(theme::kMuted, "%s", i18n::tr(action.help));
            ImGui::PopTextWrapPos();
        }
        ImGui::PushTextWrapPos(wrapAt);
        drawRowState(stream, rowState(stream, action.key, CameraStream::MiotOp::Action));
        ImGui::PopTextWrapPos();

        if (ImGui::BeginPopupModal("##confirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("%s", i18n::tr(action.label));
            ImGui::Dummy(ImVec2(0, 4));
            ImGui::TextColored(theme::kPending, "%s",
                               action.help != nullptr ? i18n::tr(action.help) : i18n::tr("This cannot be undone."));
            ImGui::Dummy(ImVec2(0, 10));

            if (ImGui::Button(i18n::tr("Cancel"), ImVec2(120, 0))) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.20f, 0.20f, 1.0f));
            if (ImGui::Button(i18n::tr("Confirm"), ImVec2(120, 0))) {
                app.invokeAction(stream, action);
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor();
            ImGui::EndPopup();
        }

        ImGui::PopID();
    }
}

// Every camera down the left, its name over its model, so switching between
// them is one click and it is always clear which one is shown.
void drawCameraList(App& app, int selected) {
    auto& streams = app.streams();
    const ImGuiStyle& style = ImGui::GetStyle();
    const float line = ImGui::GetTextLineHeight();
    const float rowHeight = line * 2.0f + style.ItemSpacing.y + style.FramePadding.y * 2.0f;

    for (size_t i = 0; i < streams.size(); ++i) {
        const CameraConfig& config = streams[i]->config;
        // Same-named cameras would otherwise share one ID.
        ImGui::PushID(static_cast<int>(i));
        const bool isSelected = static_cast<int>(i) == selected;
        if (ImGui::Selectable("##camera", isSelected, ImGuiSelectableFlags_None, ImVec2(0, rowHeight))) {
            app.setSelected(static_cast<int>(i));
        }
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect(min, max, true);
        const ImVec2 text(min.x + style.FramePadding.x, min.y + style.FramePadding.y);
        draw->AddText(text, ImGui::GetColorU32(ImGuiCol_Text), config.label().c_str());
        draw->AddText(ImVec2(text.x, text.y + line + style.ItemSpacing.y),
                      ImGui::GetColorU32(theme::kMuted), config.model.c_str());
        draw->PopClipRect();
        ImGui::PopID();
    }
}

void drawHeader(App& app, CameraStream& stream, float width) {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float left = ImGui::GetCursorPosX();
    const char* refresh = i18n::tr("Refresh");
    const char* back = i18n::tr("Back to grid");
    const float buttons = ImGui::CalcTextSize(refresh).x + ImGui::CalcTextSize(back).x +
                          style.FramePadding.x * 4.0f + style.ItemSpacing.x;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(stream.config.label().c_str());
    const float afterName = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + ImGui::GetScrollX() +
                            style.ItemSpacing.x;
    ImGui::SameLine(std::max(afterName, left + width - buttons));
    ImGui::BeginDisabled(stream.miotTask.busy());
    if (ImGui::Button(refresh)) {
        app.loadSettingsFor(stream);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(back)) {
        app.setScreen(Screen::Grid);
    }

    ImGui::TextColored(theme::kMuted, "%s  -  %s", stream.config.model.c_str(), stream.config.ip.c_str());
    // Changes say how they went on their own row; only a read is said here.
    if (stream.miotTask.busy() && stream.miotOp == CameraStream::MiotOp::Read) {
        ImGui::SameLine();
        ImGui::TextColored(theme::kPending, "%s...", i18n::tr("Reading settings"));
    }
    ImGui::Dummy(ImVec2(0, em() * 0.3f));
}

void drawSettings(App& app, CameraStream& stream, float width) {
    if (!stream.miotError.empty()) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
        ImGui::PushStyleColor(ImGuiCol_Text, theme::kFailed);
        ImGui::TextWrapped(i18n::tr("Could not complete settings operation: %s"), stream.miotError.c_str());
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 6));
        if (ImGui::Button(i18n::tr("Try again"))) {
            stream.miotError.clear();
            stream.miotLoaded = false;
            app.loadSettingsFor(stream);
        }
        return;
    }

    if (!stream.miotLoaded) {
        const ImVec2 available = ImGui::GetContentRegionAvail();
        ui::centeredNote(i18n::tr("Reading settings from the camera..."), width, available.y);
        return;
    }

    const bool storageShown = drawStorageSummary(stream);

    // Group properties as the spec does, and skip whole groups the camera
    // does not implement rather than showing empty headings.
    const char* currentGroup = nullptr;
    bool tableOpen = false;

    const auto closeTable = [&] {
        if (tableOpen) {
            ImGui::EndTable();
            ImGui::Dummy(ImVec2(0, em() * 0.6f));
            tableOpen = false;
        }
    };

    for (const auto& property : cameraProperties(stream.config.model)) {
        if (!stream.miot->supported(property) || (storageShown && isStorageSize(property.key))) {
            continue;
        }
        const std::optional<MiotValue> value = stream.miot->find(property.siid, property.piid);
        if (!value.has_value()) {
            continue;
        }

        if (currentGroup == nullptr || std::string_view(currentGroup) != property.group) {
            closeTable();
            currentGroup = property.group;
            ImGui::SeparatorText(i18n::tr(currentGroup));
            tableOpen = ImGui::BeginTable("##props", 2,
                                          ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg |
                                              ImGuiTableFlags_PadOuterX,
                                          ImVec2(width, 0));
            if (tableOpen) {
                ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthFixed,
                                        std::min(em() * 17.0f, width * 0.5f));
            }
        }

        if (tableOpen) {
            drawProperty(app, stream, property, *value);
        }
    }

    closeTable();

    if (currentGroup == nullptr && !storageShown) {
        ImGui::TextColored(theme::kMuted,
                           i18n::tr("This camera did not report any of the settings this app knows about."));
    }

    drawActions(app, stream);
}

} // namespace

void drawSettingsView(App& app) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16, 14));
    ImGui::BeginChild("##settingsroot", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();

    auto& streams = app.streams();

    if (streams.empty()) {
        const ImVec2 available = ImGui::GetContentRegionAvail();
        ui::centeredNote(i18n::tr("Add a camera first."), available.x, available.y);
        ImGui::EndChild();
        return;
    }

    int selected = app.selected();
    if (selected < 0 || selected >= static_cast<int>(streams.size())) {
        selected = 0;
        app.setSelected(0);
    }

    if (ImGui::BeginChild("##settingscameras", ImVec2(em() * 14.0f, 0), ImGuiChildFlags_Borders)) {
        drawCameraList(app, selected);
    }
    ImGui::EndChild();
    ImGui::SameLine(0.0f, em());

    // The list may have changed the selection this frame.
    selected = std::clamp(app.selected(), 0, static_cast<int>(streams.size()) - 1);
    CameraStream& stream = *streams[static_cast<size_t>(selected)];

    if (ImGui::BeginChild("##settingsmain", ImVec2(0, 0))) {
        const float width = contentWidth();
        drawHeader(app, stream, width);
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, em() * 0.3f));

        // Settings are only read on demand: each refresh is a cloud round trip,
        // so opening the panel is what triggers the first one.
        if (!stream.miotLoaded && !stream.miotTask.busy() && stream.miotError.empty()) {
            app.loadSettingsFor(stream);
        }

        if (ImGui::BeginChild("##settingsscroll", ImVec2(0, 0))) {
            drawSettings(app, stream, std::min(width, ImGui::GetContentRegionAvail().x));
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();

    ImGui::EndChild();
}

} // namespace xv
