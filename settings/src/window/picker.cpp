#include "controls/ui_parts.h"
#include "core/input/key_symbols.h"
#include "i18n/i18n.h"
#include "render/render_context.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/virtual_grid_view.h"
#include "util/file_utils.h"
#include "util/string_utils.h"
#include "window/settings_window.h"

#include <algorithm>
#include <glib.h>
#include <unistd.h>

namespace pollen {
  using namespace parts;
  namespace fs = std::filesystem;
  bool SettingsWindow::pickerOpen() const {
    return !m_pickerTarget.empty() || m_files || m_scratchpadPrompt || m_bindingView != BindingView::Closed;
  }
  void SettingsWindow::closePicker() {
    m_dispatcher.setFocus(nullptr);
    if (m_bindingView != BindingView::Closed) {
      clearFeedback();
    }
    m_bindingView = BindingView::Closed;
    m_pickerTarget.clear();
    m_files.reset();
    m_scratchpadPrompt.reset();
    m_pickerDirty = true;
    m_surface.requestLayout();
  }
  void SettingsWindow::buildPicker() {
    m_dropdown.closeSelectDropdown();
    if (m_pickerOverlay) {
      m_dispatcher.setFocus(nullptr);
      m_root->removeChild(m_pickerOverlay);
    }
    m_pickerOverlay = nullptr;
    m_pickerSearch = nullptr;
    m_pickerResults = nullptr;
    m_pickerDirty = false;
    m_pickerResultsDirty = false;
    if (!pickerOpen()) {
      m_dispatcher.restoreStashedTabFocus();
      return;
    }
    const auto w = static_cast<float>(m_width), h = static_cast<float>(m_height);
    auto overlay = box(ColorRole::Scrim, w, h);
    overlay->setZIndex(100);
    auto scrim = std::make_unique<InputArea>();
    scrim->setSize(w, h);
    scrim->setOnClick([this](const auto&) { closePicker(); });
    overlay->addChild(std::move(scrim));
    const bool binding = m_bindingView != BindingView::Closed;
    const float dw = std::min(w - 48, binding ? 710.F : m_scratchpadPrompt ? 480.F : 620.F);
    const float dh = binding ? bindingDialogHeight() : std::min(h - 48, m_scratchpadPrompt ? 250.F : 540.F);
    auto dialog = box(binding ? ColorRole::Surface : ColorRole::SurfaceContainerLow, dw, dh, 16);
    dialog->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
    auto shield = std::make_unique<InputArea>();
    shield->setSize(dw, dh);
    shield->setOnClick([](const auto&) {});
    dialog->addChild(std::move(shield));
    auto header = row(9);
    const float inset = binding ? 22 : 16;
    header->setSize(dw - 2 * inset, 42);
    std::string title;
    if (browsingActions()) {
      auto back = button("", "arrow-left", [this] { returnToBinding(); }, ButtonVariant::Ghost, 36);
      back->setTooltip(i18n::tr("settings.window.back"));
      header->addChild(std::move(back));
      title = i18n::tr(
          m_bindingView == BindingView::PressActions ? "settings.bindings.choose-press"
                                                     : "settings.bindings.choose-release"
      );
    } else if (binding) {
      header->addChild(icon("keyboard", 23));
      title = i18n::tr(m_bindingIndex ? "settings.bindings.edit" : "settings.bindings.add");
    } else if (m_scratchpadPrompt) {
      header->addChild(icon("layers-subtract", 23));
      title = i18n::tr("settings.scratchpads.choose");
    } else {
      header->addChild(icon(m_files ? "folder" : "apps", 23));
      title = m_files ? m_files->field.title() : i18n::tr("settings.widgets.add");
    }
    header->addChild(text(title, 21, ColorRole::OnSurface, FontWeight::SemiBold));
    header->addChild(ui::spacer());
    auto close = button("", "x", [this] { closePicker(); }, ButtonVariant::Ghost, 36);
    close->setTooltip(i18n::tr("common.close"));
    header->addChild(std::move(close));
    place(*dialog, std::move(header), inset, 12);
    if (browsingActions()) {
      addActionPicker(*dialog);
    } else if (binding) {
      addBindingEditor(*dialog);
    } else if (m_scratchpadPrompt) {
      addScratchpadPicker(*dialog);
    } else if (m_files) {
      addFilePicker(*dialog);
    } else {
      addWidgetPicker(*dialog);
    }
    place(*overlay, std::move(dialog), (w - dw) * .5F, (h - dh) * .5F);
    m_pickerOverlay = place(*m_root, std::move(overlay), 0, 0);
    if (m_pickerSearch) {
      m_dispatcher.setFocus(m_pickerSearch->inputArea());
    } else {
      m_dispatcher.restoreTabFocus({.index = {}, .key = m_pickerFocus});
    }
  }

  namespace {
    bool accepts(PathKind kind, const fs::path& path) {
      const auto ext = StringUtils::toLower(path.extension().string());
      if (kind == PathKind::Palette) {
        return ext == ".json";
      }
      static constexpr std::string_view images[]{".png", ".jpg", ".jpeg", ".webp", ".jxl",
                                                 ".bmp", ".gif", ".svg",  ".tga"};
      return kind == PathKind::Image && std::ranges::contains(images, ext);
    }

    struct Item {
      fs::path path;
      bool folder;
    };
    struct FileTile final : Box {
      Glyph* glyph;
      Image* thumbnail;
      Label* caption;
      fs::path loaded;

      FileTile() {
        setRadius(8);
        glyph = place(*this, icon("folder", 32), 0, 17);
        auto image = std::make_unique<Image>();
        image->setSize(78, 56);
        image->setRadius(6);
        thumbnail = place(*this, std::move(image), 0, 5);
        auto label = text("", 13);
        label->setTextAlign(TextAlign::Center);
        caption = place(*this, std::move(label), 5, 69);
      }
    };

    // The adapter outlives the grid. Only visible tiles request image decodes.
    class FileGrid final : private VirtualGridAdapter, public VirtualGridView {
    public:
      FileGrid(Renderer& renderer, std::vector<Item> items, bool images, std::function<void(fs::path)> activate)
          : m_renderer(renderer), m_items(std::move(items)), m_images(images), m_activate(std::move(activate)) {
        setAdapter(this);
        setColumns(4);
        setCellHeight(96);
        setColumnGap(5);
        setRowGap(5);
        setItemCursorShape(4);
        focusArea()->setFocusable(true);
        focusArea()->setTabStop(true);
        focusArea()->setOnKeyDown([this](const auto& key) {
          if (!key.pressed || m_items.empty()) {
            return;
          }
          const auto index = selectedIndex().value_or(0);
          if (KeySymbol::isEnterOrSpace(key.sym)) {
            onActivate(index);
          } else if (KeySymbol::isLeft(key.sym) && index) {
            setSelectedIndex(index - 1);
          } else if (KeySymbol::isRight(key.sym) && index + 1 < m_items.size()) {
            setSelectedIndex(index + 1);
          } else if (KeySymbol::isUp(key.sym)) {
            setSelectedIndex(verticalIndex(index, -1));
          } else if (KeySymbol::isDown(key.sym)) {
            setSelectedIndex(verticalIndex(index, 1));
          }
        });
      }
      ~FileGrid() override { setAdapter(nullptr); }

    private:
      std::size_t itemCount() const override { return m_items.size(); }
      std::unique_ptr<Node> createTile() override { return std::make_unique<FileTile>(); }
      void onActivate(std::size_t i) override { m_activate(m_items.at(i).path); }
      std::string itemTooltip(std::size_t i) const override { return m_items.at(i).path.filename().string(); }
      void bindTile(Node& node, std::size_t i, bool selected, bool hovered) override {
        auto& tile = static_cast<FileTile&>(node);
        const auto& item = m_items.at(i);
        const auto colors =
            itemStateColors(selected, hovered, {clearColorSpec(), colorSpecFromRole(ColorRole::OnSurface)});
        tile.setFill(colors.fill);
        tile.caption->setColor(colors.label);
        tile.glyph->setColor(selected || hovered ? colors.label : colorSpecFromRole(ColorRole::Primary));
        tile.glyph->setGlyph(item.folder ? "folder" : m_images ? "photo" : "file");
        tile.glyph->setPosition((tile.width() - 32) / 2, 17);
        const bool preview = m_images && !item.folder;
        tile.thumbnail->setVisible(preview);
        tile.thumbnail->setPosition((tile.width() - 78) / 2, 5);
        tile.glyph->setVisible(!preview);
        if (tile.loaded != item.path) {
          tile.thumbnail->clear(m_renderer);
          if (preview) {
            tile.thumbnail->setSourceFile(
                m_renderer, item.path.string(), {.targetSize = 78, .symbolicColor = std::nullopt}
            );
          }
          tile.loaded = item.path;
        }
        tile.caption->setText(item.path.filename().string());
        tile.caption->setMinWidth(tile.width() - 10);
        tile.caption->setMaxWidth(tile.width() - 10);
      }
      Renderer& m_renderer;
      std::vector<Item> m_items;
      bool m_images;
      std::function<void(fs::path)> m_activate;
    };
  } // namespace

  void SettingsWindow::applyPath(const Setting& field, const std::string& path) {
    if (!m_model.set(field, path)) {
      return;
    }
    if (field.id == "shell.avatar_path") {
      m_failedPhoto.clear();
      change(setting("profile.portrait"), std::string(path.empty() ? "Initials" : "Photo"));
    } else {
      requestBody(true);
    }
  }

  std::unique_ptr<Node> SettingsWindow::pathControl(const Setting& field, float width, bool active) {
    auto controls = row(7);
    auto input = std::make_unique<Input>();
    input->setValue(std::get<std::string>(m_model.get(field)));
    input->setSize(width - 105, 38);
    input->setFontSize(13);
    input->setEnabled(active);
    input->inputArea()->setTabFocusKey(field.id);
    input->setPlaceholder(
        field.pathKind() == PathKind::Directory ? i18n::tr("settings.picker.folder-path")
                                                : i18n::tr("settings.picker.file-path")
    );
    input->setSubmitOnEnter(true);
    input->setSubmitOnFocusLoss(true);
    input->setOnSubmit([this, &field](const std::string& path) {
      if (std::get<std::string>(m_model.get(field)) != path || (!path.empty() && path == m_failedPhoto)) {
        applyPath(field, path);
      }
    });
    controls->addChild(std::move(input));
    auto browse = button(
        i18n::tr("settings.picker.browse"), "folder", [this, &field] { openFilePicker(field); }, ButtonVariant::Outline
    );
    browse->setEnabled(active);
    controls->addChild(std::move(browse));
    return controls;
  }

  void SettingsWindow::openFilePicker(const Setting& field) {
    m_dropdown.closeSelectDropdown();
    m_dispatcher.setFocus(nullptr);
    fs::path path = std::get<std::string>(m_model.get(field));
    if (field.pathKind() != PathKind::Directory) {
      path = path.parent_path();
    }
    std::error_code ec;
    if (!path.is_absolute()
        || !fs::is_directory(path, ec)
        || access(path.c_str(), R_OK | X_OK) != 0
        || (field.id == "shell.avatar_path" && path == "/var/lib/AccountsService/icons")) {
      const auto pictures = FileUtils::defaultPicturesDirectory();
      path =
          field.pathKind() == PathKind::Image && fs::is_directory(pictures, ec) ? pictures : fs::path(g_get_home_dir());
    }
    m_files.emplace(FilePicker{field, path, false, {}});
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::browseTo(fs::path path) {
    if (!m_files) {
      return;
    }
    auto& browser = *m_files;
    path = FileUtils::expandUserPath(path.string());
    if (path.is_relative()) {
      path = browser.directory / path;
    }
    std::error_code ec;
    browser.error.clear();
    if (fs::is_directory(path, ec) && access(path.c_str(), R_OK | X_OK) == 0) {
      browser.directory = fs::canonical(path, ec);
      if (ec) {
        browser.directory = std::move(path);
      }
    } else if (
        accepts(browser.field.pathKind(), path) && fs::is_regular_file(path, ec) && access(path.c_str(), R_OK) == 0
    ) {
      applyPath(browser.field, path.string());
      closePicker();
      return;
    } else {
      browser.error = i18n::tr("settings.picker.open-error");
    }
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::addFilePicker(Box& dialog) {
    const auto& browser = *m_files;
    const auto kind = browser.field.pathKind();
    const float w = dialog.width(), h = dialog.height();
    auto toolbar = row(6);
    auto up = button("", "arrow-up", [this] { browseTo(m_files->directory.parent_path()); });
    up->setEnabled(browser.directory.has_relative_path());
    up->setTooltip(i18n::tr("settings.picker.parent"));
    toolbar->addChild(std::move(up));
    auto home = button("", "home", [this] { browseTo(g_get_home_dir()); });
    home->setTooltip(i18n::tr("settings.picker.home"));
    toolbar->addChild(std::move(home));
    const auto pictures = FileUtils::defaultPicturesDirectory();
    auto photos = button("", "photo", [this, pictures] { browseTo(pictures); });
    photos->setTooltip(i18n::tr("settings.picker.pictures"));
    std::error_code ec;
    photos->setEnabled(fs::is_directory(pictures, ec));
    toolbar->addChild(std::move(photos));
    auto path = std::make_unique<Input>();
    path->setValue(browser.directory.string());
    path->setSize(w - 208, 38);
    path->setFontSize(13);
    path->setSubmitOnEnter(true);
    path->setOnSubmit([this](const std::string& value) { browseTo(value); });
    m_pickerSearch = path.get();
    toolbar->addChild(std::move(path));
    auto hidden = button("", browser.hidden ? "eye" : "eye-off", [this] {
      m_files->hidden = !m_files->hidden;
      m_pickerDirty = true;
      m_surface.requestLayout();
    });
    hidden->setTooltip(
        browser.hidden ? i18n::tr("settings.picker.hide-hidden") : i18n::tr("settings.picker.show-hidden")
    );
    hidden->setSelected(browser.hidden);
    toolbar->addChild(std::move(hidden));
    place(dialog, std::move(toolbar), 16, 60);

    std::vector<Item> items;
    for (fs::directory_iterator it(browser.directory, ec), end; !ec && it != end; it.increment(ec)) {
      const auto& file = *it;
      const auto name = file.path().filename().string();
      if ((!browser.hidden && name.starts_with('.')) || !g_utf8_validate(name.c_str(), -1, nullptr)) {
        continue;
      }
      std::error_code error;
      const bool folder = file.is_directory(error);
      if (folder || (accepts(kind, file.path()) && file.is_regular_file(error))) {
        items.push_back({file.path(), folder});
      }
    }
    std::ranges::sort(items, [](const Item& a, const Item& b) {
      return a.folder != b.folder ? a.folder : a.path < b.path;
    });
    if (items.empty()) {
      auto message = text(
          ec ? i18n::tr("settings.picker.read-error")
              : kind == PathKind::Directory ? i18n::tr("settings.picker.no-folders")
                                            : i18n::tr("settings.picker.no-files"),
          15, ColorRole::OnSurfaceVariant
      );
      message->setMinWidth(w);
      message->setTextAlign(TextAlign::Center);
      place(dialog, std::move(message), 0, h * .5F);
    } else {
      auto grid = std::make_unique<FileGrid>(
          m_surface.renderTarget().renderer(), std::move(items), kind == PathKind::Image,
          [this](fs::path target) { browseTo(std::move(target)); }
      );
      grid->setSize(w - 32, h - 175);
      place(dialog, std::move(grid), 16, 110);
    }
    auto footer = row(8);
    footer->setSize(w - 32, 38);
    const auto hint = kind == PathKind::Image ? i18n::tr("settings.picker.image")
        : kind == PathKind::Palette           ? i18n::tr("settings.picker.palette")
                                              : i18n::tr("settings.picker.current");
    footer->addChild(text(
        browser.error.empty() ? hint : browser.error, 13,
        browser.error.empty() ? ColorRole::OnSurfaceVariant : ColorRole::Error
    ));
    footer->addChild(ui::spacer());
    footer->addChild(button(i18n::tr("common.cancel"), "", [this] { closePicker(); }, ButtonVariant::Outline));
    if (kind == PathKind::Directory) {
      auto use = button(
          i18n::tr("settings.picker.select"), "check",
          [this] {
            applyPath(m_files->field, m_files->directory.string());
            closePicker();
          },
          ButtonVariant::Primary
      );
      use->setEnabled(!ec);
      footer->addChild(std::move(use));
    }
    place(dialog, std::move(footer), 16, h - 53);
  }
} // namespace pollen
