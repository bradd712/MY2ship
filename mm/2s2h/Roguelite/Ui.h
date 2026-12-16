#pragma once
#include <ship/window/gui/GuiWindow.h>

namespace Roguelite {

class HudWindow : public Ship::GuiWindow {
  public:
    using GuiWindow::GuiWindow;
    void InitElement() override{};
    void DrawElement() override{};
    void UpdateElement() override{};
    void Draw() override; // always drawn; hides itself outside expeditions
};

} // namespace Roguelite
