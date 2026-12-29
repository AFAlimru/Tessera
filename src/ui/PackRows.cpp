#include "ui/PackView.h"
#include "ui/PackTexts.h"
#include "ui/Fonts.h"
#include "ui/OreTheme.h"
#include "ui/Overlay.h"
#include "ui/MenuMetrics.h"
#include "ui/MenuWork.h"
#include <algorithm>
#include <cmath>
#include <imgui_internal.h>
#include <tuple>
#include <utility>

namespace tessera::ui::menu {
namespace col = ore::color;
using ore::s;
namespace {
struct Texture {
    ImTextureID handle{};
    unsigned lastSeen{}, nextTry{};
    bool absent{};
};
std::map<std::tuple<int, std::string, std::uint64_t>, Texture> textures;
unsigned frame{}, uploads{}, visible{};
bool complete{};
menumetrics::Clock::duration uploadTime{};
constexpr auto kUploadBudget = std::chrono::milliseconds(2);
constexpr unsigned kUploadsPerFrame = 4;
constexpr unsigned kRetryFrames = 8;
constexpr unsigned kKeepFrames = 2;

// 槽位全满时只淘汰本帧尚未画到的旧句柄；已在本帧画过的句柄等围栏回收，不能抢用。
bool evictUnseen() {
    auto victim = textures.end();
    for (auto it = textures.begin(); it != textures.end(); ++it) {
        if (!it->second.handle || it->second.lastSeen == frame) continue;
        if (victim == textures.end() || it->second.lastSeen < victim->second.lastSeen) victim = it;
    }
    if (victim == textures.end()) return false;
    overlay::releaseTexture(victim->second.handle);
    textures.erase(victim);
    return true;
}

ImTextureID textureOf(Pack const& pack) {
    ++visible;
    auto const& name = view.tab ? pack.id : pack.name;
    auto& texture = textures[{view.tab, name, pack.stamp}];
    texture.lastSeen = frame;
    if (texture.handle || texture.absent) return texture.handle;
    auto const pixels = menubridge::image(name, pack.stamp, view.tab != 0);
    if (pixels && pixels->empty()) { texture.absent = true; return 0; }
    if (pixels && frame >= texture.nextTry && uploads < kUploadsPerFrame && uploadTime < kUploadBudget) {
        menumetrics::Scope timer{"upload"};
        auto const start = menumetrics::Clock::now();
        bool slotFull = false;
        texture.handle = overlay::createTexture(pixels->pixels.data(), pixels->width, pixels->height, &slotFull);
        uploadTime += menumetrics::Clock::now() - start;
        ++uploads;
        if (!texture.handle) {
            if (slotFull) {
                menumetrics::slotFull();
                texture.nextTry = evictUnseen() ? frame + 1 : frame + kRetryFrames;
            } else texture.nextTry = frame + kRetryFrames;
        }
    }
    if (!texture.handle) complete = false;
    return texture.handle;
}

enum class Arrow { Right, Left, Up, Down };

// A square button with an arrow drawn on it (the font may lack arrow glyphs).
bool arrowButton(char const* id, Arrow arrow, ore::Variant variant, float size, bool disabled = false) {
    bool const   pressed = ore::iconButton(id, "", variant, size, disabled);
    ImVec2 const a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    float const  lip = s(4); // the button face sits above its lip
    ImVec2 const c{(a.x + b.x) * 0.5f, (a.y + b.y - lip) * 0.5f};
    float const  r = size * 0.2f;
    ImU32 const  color = disabled ? col::TextDim : col::Text;
    ImDrawList*  dl = ImGui::GetWindowDrawList();
    switch (arrow) {
    case Arrow::Right: dl->AddTriangleFilled({c.x - r * 0.7f, c.y - r}, {c.x - r * 0.7f, c.y + r}, {c.x + r, c.y}, color); break;
    case Arrow::Left: dl->AddTriangleFilled({c.x + r * 0.7f, c.y - r}, {c.x + r * 0.7f, c.y + r}, {c.x - r, c.y}, color); break;
    case Arrow::Up: dl->AddTriangleFilled({c.x - r, c.y + r * 0.7f}, {c.x + r, c.y + r * 0.7f}, {c.x, c.y - r}, color); break;
    case Arrow::Down: dl->AddTriangleFilled({c.x - r, c.y - r * 0.7f}, {c.x + r, c.y - r * 0.7f}, {c.x, c.y + r}, color); break;
    }
    return pressed;
}
// Drag and drop: a row can be dragged within the switched-on list (order) and between the lists.
constexpr char const* kPayload = "TESSERA_PACK";
struct DragPack {
    int tab;
    int selected; // dragged from the switched-on list
    int index;
};
struct Move {
    bool   active = false;
    bool   fromSelected = false, toSelected = false;
    size_t from = 0, to = 0; // to: insert before this index (size = at the end)
};
Move gMove; // applied after both lists are drawn

// A drop target on the last item: `to` is where the dragged pack goes; the line shows where.
void dropTarget(bool selected, size_t to, ImVec2 lineMin, ImVec2 lineMax) {
    if (!ImGui::BeginDragDropTarget()) return;
    if (auto const* payload = ImGui::AcceptDragDropPayload(
            kPayload, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect
        )) {
        auto const& d = *static_cast<DragPack const*>(payload->Data);
        if (d.tab == view.tab) {
            ImGui::GetWindowDrawList()->AddRectFilled(lineMin, lineMax, col::Selection);
            if (payload->IsDelivery()) gMove = {true, d.selected != 0, selected, size_t(d.index), to};
        }
    }
    ImGui::EndDragDropTarget();
}

constexpr ImU32 kBad = col::rgb(0x4A2020), kBadHover = col::rgb(0x662A2A), kBadText = col::rgb(0xFFB0B0);

// The button that opens a pack's options: a gear drawn on it (the font may lack one).
bool gearButton(float size) {
    bool const   pressed = ore::iconButton("##options", "", ore::Variant::Dark, size);
    ImVec2 const a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImVec2 const c{(a.x + b.x) * 0.5f, (a.y + b.y - s(4)) * 0.5f};
    float const  r  = size * 0.19f;
    auto*        dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < 4; ++i) {
        float const  angle = float(i) * IM_PI * 0.25f;
        ImVec2 const d{std::cos(angle) * r * 1.45f, std::sin(angle) * r * 1.45f};
        dl->AddLine({c.x - d.x, c.y - d.y}, {c.x + d.x, c.y + d.y}, col::Text, r * 0.55f);
    }
    dl->AddCircle(c, r * 0.8f, col::Text, 0, r * 0.65f);
    dl->AddCircleFilled(c, r * 0.45f, col::Inset);
    if (ImGui::IsItemHovered()) ore::tooltip(T().options);
    return pressed;
}

void rowBackground(Pack const& p, bool selected, size_t index, float width, bool readOnly, ImVec2 at, bool& hovered) {
    float const  h  = s(68);
    ImDrawList*  dl = ImGui::GetWindowDrawList();
    ImGui::SetNextItemAllowOverlap(); // the arrow buttons on top of the row still take clicks
    ImGui::InvisibleButton("##row", {width, h});
    hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (!readOnly && ImGui::BeginDragDropSource()) {
        DragPack const d{view.tab, selected ? 1 : 0, int(index)};
        ImGui::SetDragDropPayload(kPayload, &d, sizeof d);
        ImGui::TextUnformatted(p.title.c_str());
        ImGui::EndDragDropSource();
    }
    if (!readOnly) {
        bool const after = ImGui::GetMousePos().y > at.y + h * 0.5f;
        float const y    = after ? at.y + h + s(2) : at.y - s(2);
        dropTarget(selected, index + (after ? 1 : 0), {at.x, y - s(2)}, {at.x + width, y + s(2)});
    }
    bool const bad = p.faulty(); // red, as Java shows a pack it calls incompatible
    dl->AddRectFilled(at, {at.x + width, at.y + h}, bad ? hovered ? kBadHover : kBad : hovered ? col::PanelLight : col::Inset);
    dl->AddRect(at, {at.x + width, at.y + h}, col::Outline, 0, 0, s(1));

    float const icon = h - s(12);
    ImVec2 const iconMin{at.x + s(6), at.y + s(6)};
    if (ImTextureID tex = textureOf(p))
        dl->AddImage(tex, iconMin, {iconMin.x + icon, iconMin.y + icon});
    else {
        dl->AddRectFilled(iconMin, {iconMin.x + icon, iconMin.y + icon}, col::Panel);
        dl->AddRect(iconMin, {iconMin.x + icon, iconMin.y + icon}, col::PanelEdge, 0, 0, s(1));
    }

}

// 单行控件：0 无操作，1 切换，2 上移，3 下移。
int row(Pack& p, bool selected, size_t index, size_t count, float width, bool readOnly) {
    float const h = s(68);
    ImVec2 const at = ImGui::GetCursorScreenPos();
    auto* dl = ImGui::GetWindowDrawList();
    bool hovered{};
    ImGui::PushID((view.tab ? p.id : p.name).c_str());
    rowBackground(p, selected, index, width, readOnly, at, hovered);
    float const btn     = s(30);
    int const   arrows  = readOnly ? 0 : selected ? 3 : 1;
    int const   buttons = arrows + (!readOnly && p.subpacks.size() > 1);
    float const right   = at.x + width - s(8);
    float       textMax = right - buttons * (btn + s(4)) - s(6);
    int         pressed = 0;
    auto        place   = [&](int slot) { ImGui::SetCursorScreenPos({right - (slot + 1) * (btn + s(4)) + s(4), at.y + (h - btn) * 0.5f}); };
    if (p.java || p.javaEdition) { // a chip, left of the buttons: a global pack with files for Tessera, or a Java pack
        char const* const text = p.javaEdition ? T().badgeJava : p.inFolder ? T().badgeIn : T().badge;
        float const bw = ore::badgeWidth(text);
        float const bx = right - buttons * (btn + s(4)) - bw - s(6);
        ore::badge(dl, {bx, at.y + s(8)}, text, p.inFolder ? col::Green : col::Yellow, p.inFolder ? col::Text : col::TextDark);
        textMax = bx - s(10);
    }
    if (!readOnly) {
        place(0);
        if (arrowButton("##toggle", selected ? Arrow::Left : Arrow::Right, selected ? ore::Variant::Dark : ore::Variant::Primary, btn))
            pressed = 1;
    }
    if (!readOnly && selected) {
        place(2);
        if (arrowButton("##up", Arrow::Up, ore::Variant::Dark, btn, index == 0)) pressed = 2;
        place(1);
        if (arrowButton("##down", Arrow::Down, ore::Variant::Dark, btn, index + 1 >= count)) pressed = 3;
    }

    if (buttons > arrows) {
        place(arrows);
        if (gearButton(btn)) view.options = {p.id, p.subpack};
    }

    float const tx = at.x + s(6) + h - s(12) + s(10);
    ImFont*     bold = fonts::bold() ? fonts::bold() : ImGui::GetFont();
    ImFont*     body = fonts::body() ? fonts::body() : ImGui::GetFont();
    dl->PushClipRect({tx, at.y}, {textMax, at.y + h}, true);
    dl->AddText(bold, bold->FontSize, {tx, at.y + s(8)}, col::Text, p.title.c_str());
    std::string note, more; // what is wrong with it, instead of its description
    if (p.faulty()) {
        more = faults(p);
        note = p.check->oldLayout ? T().badLayoutRow : filled(T().badRow, {std::to_string(p.check->count())});
        if (!p.check->oldLayout) note += '\n' + (p.oldVersion.empty() ? more.substr(0, more.find('\n')) : filled(T().badOld, {p.oldVersion}));
    }
    auto const* desc = !note.empty() ? note.c_str() : p.description.empty() ? T().noDesc : p.description.c_str();
    dl->AddText(body, body->FontSize, {tx, at.y + s(10) + bold->FontSize}, note.empty() ? col::TextDim : kBadText, desc, nullptr,
                textMax - tx);
    dl->PopClipRect();
    if (hovered && !(p.description.empty() && more.empty()) && pressed == 0 && !ImGui::IsAnyItemActive())
        ore::tooltip((more + (more.empty() || p.description.empty() ? "" : "\n\n") + p.description).c_str());

    ImGui::SetCursorScreenPos({at.x, at.y + h + s(4)});
    ImGui::PopID();
    return pressed;
}

// Switching a pack with errors on is asked first, like Java does with an incompatible one.
bool asks(Pack const& pack, size_t to) {
    if (!pack.faulty()) return false;
    view.confirm = {pack.name, to};
    return true;
}

} // namespace

std::string faults(Pack const& pack) {
    if (!pack.faulty()) return {};
    std::string out;
    auto const line = [&](std::string const& text) { out += (out.empty() ? "" : "\n") + text; };
    auto const list = [&](char const* text, std::set<std::string> const& names) {
        if (names.empty()) return;
        constexpr size_t kNames = 3;
        std::string some;
        size_t n = 0;
        for (auto const& name : names) {
            if (n++ == kNames) break;
            some += (some.empty() ? "" : ", ") + name;
        }
        if (names.size() > kNames) some += "...";
        line(filled(text, {std::to_string(names.size()), some}));
    };
    auto const& found = *pack.check;
    if (found.oldLayout) line(T().badLayout);
    list(T().badTextures, found.textures);
    list(T().badModels, found.models);
    list(T().badFiles, found.unreadable);
    if (!pack.oldVersion.empty()) line(filled(T().badOld, {pack.oldVersion}));
    return out;
}

void confirmEnable(bool yes) {
    auto const ask = std::exchange(view.confirm, {});
    auto&      page = view.local;
    auto const it = std::ranges::find(page.off, ask.name, &Pack::name);
    if (!yes || page.status != Status::Ready || it == page.off.end()) return;
    Pack moved = std::move(*it);
    page.off.erase(it);
    page.on.insert(page.on.begin() + std::ptrdiff_t(std::min(ask.to, page.on.size())), std::move(moved));
}

void applyMove() {
    if (!gMove.active) return;
    Move const m = gMove;
    gMove        = {};
    auto& from   = m.fromSelected ? view.page().on : view.page().off;
    auto& to     = m.toSelected ? view.page().on : view.page().off;
    if (m.from >= from.size()) return;
    if (&from == &to) {
        if (!m.toSelected) return; // the available list keeps its name order
        size_t target = m.to > m.from ? m.to - 1 : m.to;
        if (target == m.from) return;
        Pack moved = std::move(from[m.from]);
        from.erase(from.begin() + std::ptrdiff_t(m.from));
        from.insert(from.begin() + std::ptrdiff_t(std::min(target, from.size())), std::move(moved));
        return;
    }
    if (m.toSelected && asks(from[m.from], m.to)) return;
    Pack moved = std::move(from[m.from]);
    from.erase(from.begin() + std::ptrdiff_t(m.from));
    if (m.toSelected) to.insert(to.begin() + std::ptrdiff_t(std::min(m.to, to.size())), std::move(moved));
    else {
        to.push_back(std::move(moved));
        std::stable_sort(to.begin(), to.end(), [](Pack const& a, Pack const& b) { return a.name < b.name; });
    }
}

void column(char const* id, char const* title, std::vector<Pack>& list, bool selected, ImVec2 min, ImVec2 max,
            char const* emptyText, bool readOnly = false) {
    ImDrawList* dl   = ImGui::GetWindowDrawList();
    ImFont*     bold = fonts::bold() ? fonts::bold() : ImGui::GetFont();
    dl->AddText(bold, bold->FontSize, min, col::Text, title);
    float const top = min.y + bold->FontSize + s(8);
    ore::panel(dl, {min.x, top}, max, col::Inset, false);
    ImGui::SetCursorScreenPos({min.x + s(6), top + s(6)});
    ImGui::BeginChild(id, {max.x - min.x - s(12), max.y - top - s(12)}, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    float const width = ImGui::GetContentRegionAvail().x;
    if (list.empty()) ore::textWrapped(emptyText, col::TextDim);
    int    action = 0;
    size_t which  = 0;
    ImGuiListClipper clip;
    clip.Begin(static_cast<int>(list.size()), s(68) + s(4));
    while (clip.Step()) {
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
            if (int a = row(list[i], selected, i, list.size(), width, readOnly)) action = a, which = i;
        }
    }
    // The rest of the list: dropping there puts the pack at the end.
    if (!readOnly) {
        ImVec2 const at   = ImGui::GetCursorScreenPos();
        float const  rest = std::max(s(24), ImGui::GetContentRegionAvail().y);
        ImGui::InvisibleButton("##tail", {width, rest});
        dropTarget(selected, list.size(), {at.x, at.y - s(4)}, {at.x + width, at.y});
    }
    ImGui::EndChild();
    if (!action) return;
    if (action == 1) {
        if (!selected && asks(list[which], 0)) return;
        Pack moved = std::move(list[which]);
        list.erase(list.begin() + std::ptrdiff_t(which));
        if (selected) {
            view.page().off.push_back(std::move(moved));
            std::ranges::stable_sort(view.page().off, {}, &Pack::name);
        } else view.page().on.insert(view.page().on.begin(), std::move(moved));
    } else if (action == 2 && which > 0) std::swap(list[which], list[which - 1]);
    else if (action == 3 && which + 1 < list.size()) std::swap(list[which], list[which + 1]);
}

void releaseTextures() {
    for (auto const& [key, tex] : textures) overlay::releaseTexture(tex.handle);
    textures.clear();
}

void prepareTextures() {
    ++frame;
    std::erase_if(textures, [](auto const& pair) {
        if (frame - pair.second.lastSeen <= kKeepFrames) return false;
        overlay::releaseTexture(pair.second.handle);
        return true;
    });
}

void drawLists(ImVec2 min, ImVec2 max, bool readOnly) {
    visible = uploads = 0;
    complete = true;
    uploadTime = {};
    auto& page = view.page();
    bool const global = view.tab != 0;
    float const gap = s(16);
    float const width = (max.x - min.x - gap) * 0.5f;
    auto const* empty = page.on.empty() ? T().emptyFolder : T().allOn;
    column(global ? "##global_off" : "##available", global ? T().globalOff : T().available,
           page.off, false, min, {min.x + width, max.y}, global ? T().globalRest : empty, readOnly);
    column(global ? "##global_on" : "##selected", global ? T().globalOn : T().selected,
           page.on, true, {min.x + width + gap, min.y}, max, global ? T().globalNone : T().noneOn, readOnly);
    if (!readOnly) applyMove();
    menumetrics::ready(!readOnly, complete, unsigned(page.off.size() + page.on.size()), visible);
}
} // namespace tessera::ui::menu
