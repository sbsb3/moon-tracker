#include "app/icons.h"

#include <array>
#include <cmath>
#include <numbers>

namespace tracker::app {

void draw_icon(ImDrawList& list, Icon icon, ImVec2 position, float size, ImU32 color) {
    // In a square from 0 to 1.
    const auto at = [&](float x, float y) {
        return ImVec2{position.x + x * size, position.y + y * size};
    };
    const float line = size * 0.1F;
    switch (icon) {
    case Icon::main_menu: { // Three modules with their links.
        const std::array nodes{at(0.24F, 0.28F), at(0.24F, 0.74F), at(0.78F, 0.51F)};
        list.AddLine(nodes[0], nodes[2], color, line);
        list.AddLine(nodes[1], nodes[2], color, line);
        for (const auto& node : nodes) {
            list.AddCircleFilled(node, size * 0.16F, color);
        }
        break;
    }
    case Icon::menu:
        for (const float y : {0.25F, 0.5F, 0.75F}) {
            list.AddLine(at(0.18F, y), at(0.82F, y), color, line);
        }
        break;
    case Icon::undo:
    case Icon::redo: {
        // A half circle that ends in an arrow; redo is its mirror image.
        const bool mirrored = icon == Icon::redo;
        const auto side = [&](float x, float y) { return at(mirrored ? 1 - x : x, y); };
        constexpr float pi = std::numbers::pi_v<float>;
        constexpr int steps = 16;
        for (int i = 0; i <= steps; ++i) {
            const float angle = -pi / 2 + pi * static_cast<float>(i) / steps;
            list.PathLineTo(side(0.55F + 0.25F * std::cos(angle), 0.55F + 0.25F * std::sin(angle)));
        }
        list.PathLineTo(side(0.35F, 0.8F));
        list.PathStroke(color, line);
        list.AddLine(side(0.55F, 0.3F), side(0.35F, 0.3F), color, line);
        list.AddTriangleFilled(side(0.12F, 0.3F), side(0.38F, 0.1F), side(0.38F, 0.5F), color);
        break;
    }
    case Icon::play:
        list.AddTriangleFilled(at(0.25F, 0.15F), at(0.85F, 0.5F), at(0.25F, 0.85F), color);
        break;
    case Icon::play_from_start:
        list.AddRectFilled(at(0.12F, 0.15F), at(0.24F, 0.85F), color);
        list.AddTriangleFilled(at(0.34F, 0.15F), at(0.9F, 0.5F), at(0.34F, 0.85F), color);
        break;
    case Icon::play_pattern: // Between two lines that hold it.
        for (const float x : {0.12F, 0.88F}) {
            list.AddRectFilled(at(x - 0.05F, 0.12F), at(x + 0.05F, 0.88F), color);
        }
        list.AddTriangleFilled(at(0.3F, 0.22F), at(0.76F, 0.5F), at(0.3F, 0.78F), color);
        break;
    case Icon::stop:
        list.AddRectFilled(at(0.2F, 0.2F), at(0.8F, 0.8F), color);
        break;
    case Icon::record:
        list.AddCircleFilled(at(0.5F, 0.5F), size * 0.36F, color);
        break;
    case Icon::larger:
        list.AddLine(at(0.5F, 0.18F), at(0.5F, 0.82F), color, line);
        [[fallthrough]];
    case Icon::smaller:
        list.AddLine(at(0.18F, 0.5F), at(0.82F, 0.5F), color, line);
        break;
    case Icon::cut: // Scissors.
        for (const float side : {0.0F, 1.0F}) {
            const auto x = [&](float value) { return side == 0.0F ? value : 1 - value; };
            list.AddCircle(at(x(0.28F), 0.76F), size * 0.13F, color, 0, line);
            list.AddLine(at(x(0.36F), 0.65F), at(x(0.72F), 0.1F), color, line);
        }
        break;
    case Icon::copy: // A sheet in front of another.
        list.AddRect(at(0.38F, 0.36F), at(0.86F, 0.88F), color, 0, line);
        list.AddLine(at(0.14F, 0.12F), at(0.62F, 0.12F), color, line);
        list.AddLine(at(0.14F, 0.12F), at(0.14F, 0.64F), color, line);
        list.AddLine(at(0.14F, 0.64F), at(0.26F, 0.64F), color, line);
        list.AddLine(at(0.62F, 0.12F), at(0.62F, 0.24F), color, line);
        break;
    case Icon::paste: // A board with a clip.
        list.AddRect(at(0.18F, 0.2F), at(0.82F, 0.9F), color, 0, line);
        list.AddRectFilled(at(0.34F, 0.08F), at(0.66F, 0.3F), color);
        break;
    case Icon::duplicate: // A sheet, and one more.
        list.AddRectFilled(at(0.1F, 0.1F), at(0.44F, 0.9F), color);
        list.AddLine(at(0.56F, 0.5F), at(0.94F, 0.5F), color, line);
        list.AddLine(at(0.75F, 0.31F), at(0.75F, 0.69F), color, line);
        break;
    case Icon::select: // A dashed frame.
        for (const float from : {0.15F, 0.42F, 0.69F}) {
            const float to = from + 0.16F;
            for (const float side : {0.15F, 0.85F}) {
                list.AddLine(at(from, side), at(to, side), color, line);
                list.AddLine(at(side, from), at(side, to), color, line);
            }
        }
        break;
    case Icon::navigate: // Arrows in four directions.
        list.AddLine(at(0.2F, 0.5F), at(0.8F, 0.5F), color, line);
        list.AddLine(at(0.5F, 0.2F), at(0.5F, 0.8F), color, line);
        list.AddTriangleFilled(at(0.05F, 0.5F), at(0.25F, 0.35F), at(0.25F, 0.65F), color);
        list.AddTriangleFilled(at(0.95F, 0.5F), at(0.75F, 0.35F), at(0.75F, 0.65F), color);
        list.AddTriangleFilled(at(0.5F, 0.05F), at(0.35F, 0.25F), at(0.65F, 0.25F), color);
        list.AddTriangleFilled(at(0.5F, 0.95F), at(0.35F, 0.75F), at(0.65F, 0.75F), color);
        break;
    }
}

bool icon_button(const char* id, Icon icon) {
    const float height = ImGui::GetFrameHeight();
    const auto position = ImGui::GetCursorScreenPos();
    ImGui::PushID(id);
    const bool pressed = ImGui::Button("##icon", {height, height});
    ImGui::PopID();
    const float size = ImGui::GetFontSize();
    const float inset = (height - size) / 2;
    draw_icon(*ImGui::GetWindowDrawList(), icon, {position.x + inset, position.y + inset}, size,
              ImGui::GetColorU32(ImGuiCol_Text));
    return pressed;
}

} // namespace tracker::app
