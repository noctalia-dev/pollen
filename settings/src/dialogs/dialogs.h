#pragma once

#include "dialogs/dialog.h"

class Input;
class InputDispatcher;
class Renderer;
struct KeyboardEvent;

namespace pollen {
  struct DialogsHost {
    InputDispatcher& dispatcher;
    std::function<void()> closeDropdown;
    std::function<void()> requestLayout;
    std::function<void()> draftClosed;
  };

  // Shows one dialog at a time. A feature opens a dialog by describing it and never touches its nodes.
  class Dialogs {
  public:
    using Describe = std::function<Dialog()>;

    explicit Dialogs(DialogsHost host);

    // Opens a dialog and focuses the control keyed `focus`. While one is open this rebuilds it in place.
    // An option list starts at `optionsScroll`.
    void open(Describe describe, std::string focus = {}, float optionsScroll = 0);
    // A choice returns to the enclosing form, if any, with focus back on the trigger.
    void openPicker(std::function<Dialog(std::function<void()>)> describe, std::string focus);
    // Describes and builds the open dialog again, keeping the scroll position.
    void rebuild();
    void rebuild(std::string focus);
    // Fills the option list again, for a filter that changed.
    void refreshOptions();
    void close();

    bool isOpen() const { return m_dialog.has_value(); }
    bool editsDraft() const { return m_dialog && m_dialog->editsDraft(); }
    // False between opening a dialog and its first frame.
    bool visible() const { return m_overlay != nullptr; }
    const std::string& focus() const { return m_focus; }
    // The scrolling part of the open dialog.
    const ScrollView* body() const { return m_body; }

    // Call before the scene is destroyed. The next sync() builds the dialog into the new one.
    void detach();
    void sync(Node& root, Renderer& renderer);
    void focusSearch();
    // Returns true when the open dialog used the key press.
    bool keyPressed(const KeyboardEvent& event);

  private:
    void build(Node& root, Renderer& renderer);
    std::unique_ptr<Flex> header(float width);
    // Adds the scrolling body of an editor, leaving `bottom` free under it.
    void addBody(Box& dialog, float bottom);
    void addDraft(Box& dialog, const DraftContent& draft, Renderer& renderer);
    void addOptions(Box& dialog, const OptionContent& options, Renderer& renderer);
    void fillOptions(const OptionContent& options);
    void rememberScroll();
    void forgetNodes();
    float inset() const;

    DialogsHost m_host;
    Describe m_describe;
    std::optional<Dialog> m_dialog;
    Box* m_overlay = nullptr;
    Input* m_search = nullptr;
    ScrollView* m_body = nullptr;
    std::string m_focus, m_query;
    std::size_t m_limit = 0;
    float m_scroll = 0, m_optionsScroll = 0;
    bool m_dirty = false, m_optionsDirty = false;
  };
} // namespace pollen
