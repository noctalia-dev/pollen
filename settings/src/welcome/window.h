#pragma once

#include "app/window.h"
#include "backends/desktop/store.h"
#include "backends/umbriel/store.h"
#include "core/files/file_chooser.h"
#include "dialogs/dialogs.h"
#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/select_dropdown_popup.h"
#include "ui/palette.h"
#include "wayland/toplevel_surface.h"

#include <thread>

class Box;
class Button;
class Flex;
class Renderer;
class TextInputService;
struct KeyboardEvent;

namespace pollen {
  inline constexpr auto kWelcomeAppId = "dev.noctalia.Pollen.Welcome";

  class WelcomeWindow {
  public:
    WelcomeWindow(WaylandConnection& wayland, RenderContext& render, TextInputService& textInput, ThemeCallback theme);
    ~WelcomeWindow();
    bool open();
    void present(const std::string& token);
    bool running() const { return m_surface.isRunning(); }

  private:
    enum class Step { Welcome, Language, Location, Appearance, Finish };
    void keyboard(const KeyboardEvent& event);
    void prepare(bool layout);
    void rebuild();
    void go(Step step);
    void advance();
    void finish(bool skip);
    void problem(std::string_view key);
    void build(Renderer& renderer, float width, float height);
    void welcome(Renderer& renderer, float width, float height);
    static std::unique_ptr<Box> badge(Renderer& renderer, std::string_view glyph, ColorRole background, float height);
    void page(Flex& content, Renderer& renderer, float width, float height);
    void language(Flex& content, float width);
    void keyboardLayout(Flex& content, float width);
    std::string keyboardLabel() const;
    void segments(Flex& content, std::string_view id);
    void scanWallpapers();
    void appearance(Flex& content, Renderer& renderer, float width, float height);
    void chooseImage();
    std::string wallpaperName() const;
    void previewTheme();
    void load();
    WaylandConnection& m_wayland;
    RenderContext& m_render;
    TextInputService& m_textInput;
    ThemeCallback m_theme;
    Model m_model;
    desktop::Store m_desktop;
    umbriel::Store m_umbriel;
    Step m_step = Step::Welcome;
    std::string m_error;
    std::string m_initialMode;
    std::string m_wallpaper;
    std::shared_ptr<StringList> m_wallpapers = std::make_shared<StringList>();
    std::jthread m_scan;
    std::size_t m_first = 0;
    std::string m_custom;
    bool m_ready = false;
    bool m_dirty = true;
    bool m_transition = true;
    AnimationManager m_animations;
    InputDispatcher m_dispatcher;
    ToplevelSurface m_surface;
    SelectDropdownPopup m_dropdown;
    Dialogs m_dialogs;
    std::unique_ptr<Box> m_root;
    Button* m_close = nullptr;
    FileChooser m_chooser;
  };
} // namespace pollen
