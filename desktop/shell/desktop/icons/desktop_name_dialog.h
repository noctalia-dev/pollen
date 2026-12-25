#pragma once

#include "shell/desktop/icons/desktop_folder.h"
#include "shell/dialogs/dialog_popup_host.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <thread>

class ConfigService;
class Flex;
class Input;
class Label;
class LayerSurface;

class DesktopNameDialog final : public DialogPopupHost {
public:
  DesktopNameDialog(WaylandConnection& wayland, RenderContext& renderer, ConfigService& config);
  ~DesktopNameDialog() override;

  void open(
      wl_output* output, LayerSurface& parent, std::optional<DesktopFile> file,
      std::function<void(const std::filesystem::path&)> completed
  );
  using DialogPopupHost::destroyPopup;

private:
  std::unique_ptr<Flex> buildSheet();
  std::uint32_t measuredHeight(Renderer& renderer, float contentWidth) const;
  void populateContent(Node* content, std::uint32_t width, std::uint32_t height) override;
  void layoutSheet(float width, float height) override;
  InputArea* initialFocusArea() override;
  void cancelToFacade() override {}
  void onSheetClose() override;
  void submit();

  LayerPopupHostRegistry m_hosts;
  LayerSurface* m_parent = nullptr;
  wl_output* m_output = nullptr;
  std::unique_ptr<Flex> m_preparedSheet;
  Flex* m_sheet = nullptr;
  Input* m_field = nullptr;
  Label* m_message = nullptr;
  std::optional<DesktopFile> m_file;
  std::function<void(const std::filesystem::path&)> m_completed;
  bool m_busy = false;
  std::jthread m_worker;
};
