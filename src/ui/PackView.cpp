#include "ui/PackView.h"
#include "ui/PackTexts.h"
#include "ui/Fonts.h"
#include "ui/OreTheme.h"
#include "ui/Overlay.h"
#include "ui/MenuMetrics.h"
#include "game/LoadingScreen.h"
#include <algorithm>
#include <imgui_internal.h>

namespace tessera::ui::menu {
namespace col = ore::color;
using ore::s;
namespace {
bool header(ImDrawList* dl, ImVec2 min, ImVec2 max) {
    auto& gTab = view.tab;
    auto& gShowHelp = view.help;
    float const headerH = s(60);
    ore::panel(dl, min, {max.x, min.y + headerH}, col::PanelLight, true);
    ImFont* title = fonts::title() ? fonts::title() : ImGui::GetFont();
    dl->AddText(title, title->FontSize, {min.x + s(16), min.y + (headerH - title->FontSize) * 0.5f}, col::Text, T().title);
    float const tw = title->CalcTextSizeA(title->FontSize, FLT_MAX, 0, T().title).x;
    // Tabs: Tessera's folder (editable) and the game's global packs (shown only).
    ImGui::SetCursorScreenPos({min.x + s(34) + tw, min.y + (headerH - s(40)) * 0.5f});
    if (ore::button("##tab0", T().tabFolder, gTab == 0 ? ore::Variant::Primary : ore::Variant::Dark, {0, s(40)})) gTab = 0;
    ore::tooltip(T().note); // what a tab is for shows only while pointing at it (the help sheet says it too)
    ImGui::SameLine(0, s(8));
    if (ore::button("##tab1", T().tabGlobal, gTab == 1 ? ore::Variant::Primary : ore::Variant::Dark, {0, s(40)})) gTab = 1;
    ore::tooltip(T().globalNote);
    ImGui::SetCursorScreenPos({max.x - s(94) - s(150), min.y + (headerH - ImGui::GetFrameHeight()) * 0.5f});
    ImGui::SetNextItemWidth(s(138));
    languagePicker();
    ImGui::SetCursorScreenPos({max.x - s(94) - s(150) - s(98), min.y + (headerH - ImGui::GetFrameHeight()) * 0.5f});
    ImGui::SetNextItemWidth(s(90));
    zoomPicker();
    ImGui::SetCursorScreenPos({max.x - s(48), min.y + (headerH - s(38)) * 0.5f});
    bool closed = ore::iconButton("##close", "X", ore::Variant::Dark, s(38));
    ImGui::SetCursorScreenPos({max.x - s(94), min.y + (headerH - s(38)) * 0.5f});
    if (ore::iconButton("##help", "?", gShowHelp ? ore::Variant::Primary : ore::Variant::Dark, s(38))) gShowHelp = !gShowHelp;

    return closed;
}

// 返回按下的按钮：0 无，1 复制过去，2 移动过去。
int body(ImDrawList* dl, ImVec2 min, ImVec2 max) {
    int const gTab = view.tab;
    menumetrics::page(gTab);
    bool const gShowHelp = view.help;
    auto const& gSkippedText = view.skipped;
    float const headerH = s(60), footerH = s(64), pad = s(16);
    int          bring = 0;
    ImVec2 const bodyMin{min.x + pad, min.y + headerH + pad};
    bool const         offerCopy = gTab == 1 && !gShowHelp && canCopy();
    std::string        noteText  = gTab == 0 ? (gSkippedText.empty() ? "" : T().skipped + gSkippedText) : std::string(offerCopy ? T().copyNote : "");
    if (gTab == 0 && !gShowHelp && view.local.hasJava)
        noteText = T().javaNote + (noteText.empty() ? "" : "\n" + noteText);
    if (gTab == 0 && !gShowHelp && view.notSaved) noteText = T().notSaved + (noteText.empty() ? "" : "\n" + noteText);
    float const        noteWrap  = max.x - pad - bodyMin.x;
    float const        btnW      = s(132);
    float const        copyWrap  = noteWrap - btnW * 2 - s(28); // the note beside the two buttons: two lines where it is long
    float const        noteH     = noteText.empty() ? 0.0f
                                 : offerCopy       ? s(50)
                                                   : ImGui::CalcTextSize(noteText.c_str(), nullptr, false, noteWrap).y + s(10);
    ImVec2 const       bodyMax{max.x - pad, max.y - footerH - noteH};
    if (noteH > 0) {
        dl->PushClipRect({bodyMin.x, bodyMax.y}, {bodyMax.x, bodyMax.y + noteH}, true);
        ImVec2 const textSize = ImGui::CalcTextSize(noteText.c_str(), nullptr, false, offerCopy ? copyWrap : noteWrap);
        float const  textY    = offerCopy ? bodyMax.y + s(8) + (s(38) - textSize.y) * 0.5f : bodyMax.y + s(6);
        dl->AddText(nullptr, 0, {bodyMin.x, textY}, col::Yellow, noteText.c_str(), nullptr,
                    offerCopy ? copyWrap : noteWrap);
        dl->PopClipRect();
        if (offerCopy) {
            ImGui::SetCursorScreenPos({bodyMin.x + textSize.x + s(16), bodyMax.y + s(8)});
            bool const copy = ore::button("##copy", T().copy, ore::Variant::Primary, {btnW, s(38)});
            if (ImGui::IsItemHovered()) ore::tooltip(T().copyTip);
            ImGui::SameLine(0, s(12));
            bool const move = ore::button("##move", T().move, ore::Variant::Secondary, {btnW, s(38)});
            if (ImGui::IsItemHovered()) {
                std::string mixed; // packs that would lose something the game shows
                for (auto const& p : view.global.on)
                    if (p.java && !p.inFolder && !p.onlyJava) mixed += (mixed.empty() ? "" : ", ") + p.title;
                std::string tip = T().moveTip;
                if (!mixed.empty()) tip += "\n\n" + std::string(T().moveWarn) + mixed;
                ore::tooltip(tip.c_str());
            }
            if (copy) bring = 1;
            else if (move) bring = 2;
        }
    }
    bool const checking = !view.tab && view.local.status == Status::Checking;
    if (!gShowHelp && (view.editable() || checking)) drawLists(bodyMin, bodyMax, !view.editable());
    else if (!gShowHelp) {
        dl->AddText(bodyMin, col::TextDim, statusText(view.page().status == Status::Failed));
        menumetrics::ready(false, false, 0, 0);
    }

    if (gShowHelp) { // in place of the lists; ? or Esc closes it
        menumetrics::ready(false, false, 0, 0);
        ImVec2 const hMin{bodyMin.x, bodyMin.y}, hMax{bodyMax.x, bodyMax.y};
        ore::panel(dl, hMin, hMax, col::PanelLight, true);
        ImFont* bold = fonts::bold() ? fonts::bold() : ImGui::GetFont();
        dl->AddText(bold, bold->FontSize, {hMin.x + s(20), hMin.y + s(16)}, col::Text, T().helpTitle);
        ImGui::SetCursorScreenPos({hMin.x + s(20), hMin.y + s(24) + bold->FontSize});
        ImGui::BeginChild("##help_text", {hMax.x - hMin.x - s(40), hMax.y - hMin.y - s(40) - bold->FontSize}, ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoBackground);
        ore::textWrapped(T().help, col::Text);
        ImGui::EndChild();
    }

    return bring;
}

void footer(ImDrawList* dl, ImVec2 min, ImVec2 max, bool closed, int bring) {
    float const footerH = s(64), pad = s(16);
    float const by = max.y - footerH + (footerH - s(42)) * 0.5f;
    ImGui::SetCursorScreenPos({min.x + pad, by});
    if (ore::button("##folder", T().openFolder, ore::Variant::Dark, {0, s(42)})) openFolder();
    // The loading screen while packs reload (game/LoadingScreen), on or off.
    {
        ImGui::SetCursorScreenPos({ImGui::GetItemRectMax().x + s(18), by + (s(42) - s(30)) * 0.5f});
        bool on = game::loading::enabled();
        if (ore::toggle("##loading", &on)) game::loading::setEnabled(on);
        bool hovered = ImGui::IsItemHovered();
        ImVec2 const at{ImGui::GetItemRectMax().x + s(8), by + (s(42) - ImGui::GetFontSize()) * 0.5f};
        dl->AddText(at, col::Text, T().loading);
        ImVec2 const textMax{at.x + ImGui::CalcTextSize(T().loading).x, at.y + ImGui::GetFontSize()};
        hovered = hovered || ImGui::IsMouseHoveringRect(at, textMax);
        if (hovered) ore::tooltip(T().loadingTip);
    }
    ImGui::SetCursorScreenPos({max.x - pad - s(260), by});
    bool const cancel = ore::button("##cancel", T().cancel, ore::Variant::Secondary, {s(120), s(42)});
    ImGui::SameLine(0, s(20));
    bool const done = ore::button("##done", T().done, ore::Variant::Primary, {s(120), s(42)}, !view.editable());

    ImGui::End();
    if (bring == 1) finish(true, true);
    else if (bring == 2) finish(true, false, true);
    else if (done) finish(true);
    else if (closed || cancel) finish(false);
}

// Over everything else, which takes no clicks meanwhile.
void confirmBox(ImVec2 display) {
    auto const it = std::ranges::find(view.local.off, view.confirm.name, &Pack::name);
    if (it == view.local.off.end()) {
        view.confirm = {};
        return;
    }
    std::string const text = filled(T().badBody, {it->title}) + "\n\n" + faults(*it);
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(display);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) return confirmEnable(false);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::SetNextWindowFocus();
    ImGui::Begin("##tessera_confirm", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled({0, 0}, display, col::Dim);
    ImFont*      bold   = fonts::bold() ? fonts::bold() : ImGui::GetFont();
    float const  pad    = s(20), width = std::min(display.x - s(48), s(560)), wrap = width - pad * 2;
    float const  textH  = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap).y;
    float const  height = pad + bold->FontSize + s(12) + textH + s(20) + s(42) + pad;
    ImVec2 const min{(display.x - width) * 0.5f, (display.y - height) * 0.5f};
    ore::panel(dl, min, {min.x + width, min.y + height}, col::Panel, true);
    dl->AddText(bold, bold->FontSize, {min.x + pad, min.y + pad}, col::Text, T().badTitle);
    dl->AddText(nullptr, 0, {min.x + pad, min.y + pad + bold->FontSize + s(12)}, col::Text, text.c_str(), nullptr, wrap);
    ImGui::SetCursorScreenPos({min.x + width - pad - s(260), min.y + height - pad - s(42)});
    bool const no = ore::button("##no", T().cancel, ore::Variant::Secondary, {s(120), s(42)});
    ImGui::SameLine(0, s(20));
    bool const yes = ore::button("##yes", T().badYes, ore::Variant::Primary, {s(120), s(42)});
    ImGui::End();
    if (yes || no) confirmEnable(yes);
}

// Which form of a global pack the game should use, over everything else like confirmBox.
void optionsBox(ImVec2 display) {
    Pack* pack = nullptr;
    for (auto* list : {&view.global.on, &view.global.off})
        for (auto& p : *list)
            if (p.id == view.options.id) pack = &p;
    if (!pack || view.tab != 1 || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        view.options = {};
        return;
    }
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(display);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::SetNextWindowFocus();
    ImGui::Begin("##tessera_options", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled({0, 0}, display, col::Dim);
    ImFont*     bold = fonts::bold() ? fonts::bold() : ImGui::GetFont();
    float const pad = s(20), gap = s(6), width = std::min(display.x - s(48), s(680));
    float const inner = width - pad * 2, wrap = inner - s(28);
    std::vector<float> heights;
    float              all = 0;
    for (auto const& one : pack->subpacks) {
        heights.push_back(ImGui::CalcTextSize(one.name.c_str(), nullptr, false, wrap).y + s(20));
        all += heights.back() + gap;
    }
    float const head = pad + bold->FontSize + s(14), foot = s(18) + s(42) + pad;
    float const listH = std::min(all, display.y - s(48) - head - foot);
    float const height = head + listH + foot;
    ImVec2 const min{(display.x - width) * 0.5f, (display.y - height) * 0.5f};
    ore::panel(dl, min, {min.x + width, min.y + height}, col::Panel, true);
    dl->PushClipRect(min, {min.x + width - pad, min.y + height}, true);
    dl->AddText(bold, bold->FontSize, {min.x + pad, min.y + pad}, col::Text, pack->title.c_str());
    dl->PopClipRect();
    ImGui::SetCursorScreenPos({min.x + pad, min.y + head});
    ImGui::BeginChild("##forms", {inner, listH}, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    auto*       rows  = ImGui::GetWindowDrawList();
    float const rowW  = ImGui::GetContentRegionAvail().x;
    ImVec2      at    = ImGui::GetCursorScreenPos();
    for (size_t i = 0; i < pack->subpacks.size(); ++i) {
        auto const& one = pack->subpacks[i];
        ImGui::PushID(int(i));
        ImGui::SetCursorScreenPos(at);
        if (ImGui::InvisibleButton("##form", {rowW, heights[i]})) view.options.folder = one.folder;
        bool const hovered = ImGui::IsItemHovered(), picked = view.options.folder == one.folder;
        ImVec2 const end{at.x + rowW, at.y + heights[i]};
        rows->AddRectFilled(at, end, hovered ? col::PanelLight : col::Inset);
        rows->AddRect(at, end, picked ? col::Selection : col::Outline, 0, 0, s(picked ? 3 : 1));
        rows->AddText(nullptr, 0, {at.x + s(14), at.y + s(10)}, col::Text, one.name.c_str(), nullptr, wrap);
        at.y = end.y + gap;
        ImGui::PopID();
    }
    ImGui::SetCursorScreenPos(at);
    ImGui::Dummy({0, 0});
    ImGui::EndChild();
    ImGui::SetCursorScreenPos({min.x + width - pad - s(260), min.y + height - pad - s(42)});
    bool const no = ore::button("##no", T().cancel, ore::Variant::Secondary, {s(120), s(42)});
    ImGui::SameLine(0, s(20));
    bool const yes = ore::button("##yes", T().pick, ore::Variant::Primary, {s(120), s(42)});
    ImGui::End();
    if (yes) pack->subpack = view.options.folder;
    if (yes || no) view.options = {};
}

} // namespace

void render() {
    ImGuiIO& io = ImGui::GetIO();
    CURSORINFO ci{sizeof(ci)};
    io.MouseDrawCursor = GetCursorInfo(&ci) && !(ci.flags & CURSOR_SHOWING);
    bool const choosing = !view.options.id.empty();
    bool const asking = choosing || !view.confirm.name.empty(); // the keys are for the question then
    if (!asking && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && ImGui::GetActiveID() == 0) {
        if (view.help) view.help = false;
        else return finish(false);
    }
    if (!asking && ImGui::IsKeyPressed(ImGuiKey_Tab, false) && ImGui::GetActiveID() == 0) view.tab ^= 1;
    if (!asking && io.KeyCtrl) {
        int const now = zoomIndex();
        if (io.MouseWheel != 0) chooseZoom(now + (io.MouseWheel > 0 ? 1 : -1));
        else if (ImGui::IsKeyPressed(ImGuiKey_Equal, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, false)) chooseZoom(now + 1);
        else if (ImGui::IsKeyPressed(ImGuiKey_Minus, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, false)) chooseZoom(now - 1);
        else if (ImGui::IsKeyPressed(ImGuiKey_0, false) || ImGui::IsKeyPressed(ImGuiKey_Keypad0, false)) resetZoom();
    }
    ImVec2 const display = io.DisplaySize;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(display);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::Begin("##tessera_packs", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings
                     | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled({0, 0}, display, col::Dim);
    float const margin = std::max(s(24), display.y * 0.05f);
    float const width = std::min(display.x - margin * 2, s(1100));
    ImVec2 const min{(display.x - width) * 0.5f, margin};
    ImVec2 const max{min.x + width, display.y - margin};
    ore::panel(dl, min, max, col::Panel, true);
    bool const closed = header(dl, min, max);
    int const  bring = body(dl, min, max);
    footer(dl, min, max, closed, bring);
    if (choosing) optionsBox(display);
    else if (asking) confirmBox(display);
}
} // namespace tessera::ui::menu
