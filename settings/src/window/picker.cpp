#include "controls/ui_parts.h"
#include "core/input/key_symbols.h"
#include "i18n/i18n.h"
#include "render/render_context.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/select.h"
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
  SettingsWindow::PickerKind SettingsWindow::pickerKind() const {
    if (browsingActions() || m_rulePicker) {
      return PickerKind::OptionPicker;
    }
    if (m_bindingView != BindingView::Closed) {
      return PickerKind::BindingEditor;
    }
    if (m_model.ruleDraft) {
      return PickerKind::RuleEditor;
    }
    if (m_model.displayPreviewing()) {
      return PickerKind::DisplayPreview;
    }
    if (m_scratchpadPrompt) {
      return PickerKind::ScratchpadPrompt;
    }
    if (m_files) {
      return PickerKind::Files;
    }
    if (!m_pickerTarget.empty()) {
      return PickerKind::WidgetPicker;
    }
    return PickerKind::None;
  }
  bool SettingsWindow::pickerOpen() const { return pickerKind() != PickerKind::None; }
  void SettingsWindow::closePicker() {
    m_dispatcher.setFocus(nullptr);
    if (m_bindingView != BindingView::Closed || m_model.ruleDraft) {
      clearFeedback();
    }
    m_bindingView = BindingView::Closed;
    m_pickerTarget.clear();
    m_files.reset();
    m_scratchpadPrompt.reset();
    m_rulePicker.reset();
    m_model.ruleDraft.reset();
    if (!m_ruleFields.empty()) {
      m_listPicker.clear();
      m_ruleFields.clear();
      m_rulePatterns.clear();
      m_ruleTargets.clear();
      m_manualRuleTarget = false;
    }
    m_pickerDirty = true;
    m_surface.requestLayout();
  }
  void SettingsWindow::buildPicker(Renderer& renderer) {
    m_dropdown.closeSelectDropdown();
    if (m_model.ruleDraft && m_pickerResults && !m_pickerSearch) {
      m_ruleScroll = m_pickerResults->scrollOffset();
    }
    if (m_pickerOverlay) {
      m_dispatcher.setFocus(nullptr);
      m_root->removeChild(m_pickerOverlay);
    }
    m_pickerOverlay = nullptr;
    m_pickerSearch = nullptr;
    m_pickerResults = nullptr;
    m_countdown = nullptr;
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
    const bool preview = m_model.displayPreviewing();
    scrim->setOnClick([this](const auto&) {
      if (!m_model.displayPreviewing()) {
        closePicker();
      }
    });
    overlay->addChild(std::move(scrim));
    const auto kind = pickerKind();
    const bool binding = m_bindingView != BindingView::Closed;
    const bool editor = binding || m_model.ruleDraft;
    const float dw = std::min(
        w - 48,
        binding                               ? 710.F
            : m_model.ruleDraft               ? 704.F
            : (m_scratchpadPrompt || preview) ? 480.F
                                              : 620.F
    );
    const float pickerHeight = binding ? 850.F
        : m_model.ruleDraft            ? 660.F
        : preview                      ? 174.F
        : m_scratchpadPrompt           ? 250.F
                                       : 540.F;
    const float dh = editingBinding() ? h - 48 : std::min(h - 48, pickerHeight);
    auto dialog = box(editor ? ColorRole::Surface : ColorRole::SurfaceContainerLow, dw, dh, 16);
    dialog->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
    auto shield = std::make_unique<InputArea>();
    auto* backdrop = shield.get();
    shield->setOnClick([](const auto&) {});
    dialog->addChild(std::move(shield));
    auto header = row(9);
    const float inset = editor ? 22 : 16;
    header->setSize(dw - 2 * inset, 42);
    std::string title;
    switch (kind) {
    case PickerKind::OptionPicker: {
      auto back = button(
          "", "arrow-left",
          [this] {
            if (m_rulePicker) {
              returnToRule();
            } else {
              returnToBinding();
            }
          },
          ButtonVariant::Ghost, 36
      );
      back->setTooltip(i18n::tr("settings.window.back"));
      header->addChild(std::move(back));
      title = m_rulePicker
          ? i18n::tr(*m_rulePicker == RuleSection::Conditions ? "settings.rules.condition" : "settings.rules.effect")
          : i18n::tr("settings.bindings.choose");
      break;
    }
    case PickerKind::BindingEditor:
      header->addChild(icon("keyboard", 23));
      title = i18n::tr(m_bindingIndex ? "settings.bindings.edit" : "settings.bindings.add");
      break;
    case PickerKind::RuleEditor: {
      header->addChild(icon("list-details", 23));
      const bool edit = m_model.ruleDraft->index.has_value();
      title = m_model.ruleDraft->page == "layers"
          ? i18n::tr(edit ? "settings.rules.edit-layer" : "settings.rules.add-layer")
          : i18n::tr(edit ? "settings.rules.edit-window" : "settings.rules.add-window");
      break;
    }
    case PickerKind::DisplayPreview:
      header->addChild(icon("device-desktop", 23));
      title = i18n::tr("settings.displays.keep-question");
      break;
    case PickerKind::ScratchpadPrompt:
      header->addChild(icon("layers-subtract", 23));
      title = i18n::tr("settings.scratchpads.choose");
      break;
    case PickerKind::Files:
      header->addChild(icon("folder", 23));
      title = m_files->field.title();
      break;
    case PickerKind::WidgetPicker:
      header->addChild(icon("apps", 23));
      title = i18n::tr("settings.widgets.add");
      break;
    case PickerKind::None:
      break;
    }
    header->addChild(text(title, 21, ColorRole::OnSurface, FontWeight::SemiBold));
    header->addChild(ui::spacer());
    if (!preview) {
      auto close = button("", "x", [this] { closePicker(); }, ButtonVariant::Ghost, 36);
      close->setTooltip(i18n::tr("common.close"));
      header->addChild(std::move(close));
    }
    place(*dialog, std::move(header), inset, 12);
    switch (kind) {
    case PickerKind::OptionPicker:
      addOptionPicker(*dialog, renderer);
      break;
    case PickerKind::BindingEditor:
    case PickerKind::RuleEditor:
      addEditor(*dialog, renderer);
      break;
    case PickerKind::DisplayPreview:
      addDisplayConfirmation(*dialog);
      break;
    case PickerKind::ScratchpadPrompt:
      addScratchpadPicker(*dialog);
      break;
    case PickerKind::Files:
      addFilePicker(*dialog);
      break;
    case PickerKind::WidgetPicker:
      addWidgetPicker(*dialog);
      break;
    case PickerKind::None:
      break;
    }
    backdrop->setSize(dw, dialog->height());
    const auto top = (h - dialog->height()) * .5F;
    place(*overlay, std::move(dialog), (w - dw) * .5F, top);
    m_pickerOverlay = place(*m_root, std::move(overlay), 0, 0);
    if (m_pickerSearch) {
      m_dispatcher.setFocus(m_pickerSearch->inputArea());
    } else {
      m_dispatcher.restoreTabFocus({.index = {}, .key = m_pickerFocus});
    }
  }

  void SettingsWindow::addEditor(Box& dialog, Renderer& renderer) {
    const float w = dialog.width() - 44;
    float h = dialog.height();
    auto footer = row(9);
    footer->setSize(w, 44);
    footer->addChild(ui::spacer());
    footer->addChild(button(i18n::tr("common.cancel"), "", [this] { closePicker(); }, ButtonVariant::Outline, 38));
    auto save = button(
        i18n::tr(m_model.ruleDraft ? "settings.rules.save" : "settings.bindings.save"), "check",
        [this] {
          if (m_model.ruleDraft) {
            saveRule();
          } else {
            saveBinding();
          }
        },
        ButtonVariant::Primary, 38
    );
    save->setTooltip(i18n::tr(m_model.ruleDraft ? "settings.rules.save-hint" : "settings.bindings.save-hint"));
    footer->addChild(std::move(save));

    auto body = std::make_unique<ScrollView>();
    body->setScrollbarVisible(true);
    body->setViewportPaddingH(0);
    body->setViewportPaddingV(0);
    auto& content = *body->content();
    content.setAlign(FlexAlign::Stretch);
    content.setPadding(8, 10, m_model.ruleDraft ? 14 : 8, 2);
    content.setGap(m_model.ruleDraft ? 18 : 14);
    if (m_model.ruleDraft) {
      body->requestScrollToOffset(m_ruleScroll);
      addRuleSection(*body, RuleSection::Conditions);
      addRuleSection(*body, RuleSection::Changes);
    } else {
      addBindingEditor(*body, std::min(380.F, w * .60F));
    }
    LayoutConstraints constraints;
    constraints.setExactWidth(w + 12);
    h = std::min(h, content.measure(renderer, constraints).height + 128);
    dialog.setSize(dialog.width(), h);
    body->setSize(w + 12, h - 128);
    m_pickerResults = place(dialog, std::move(body), 20, 58);
    place(dialog, dividerLine(w), 22, h - 64);
    place(dialog, std::move(footer), 22, h - 54);
  }

  void SettingsWindow::addOptionPicker(Box& dialog, Renderer& renderer) {
    const float w = dialog.width() - 32;
    auto filter = row(8);
    filter->setSize(w, 40);
    auto refresh = [this] {
      m_pickerResultsDirty = true;
      m_surface.requestLayout();
    };
    auto search = ui::input({
        .out = &m_pickerSearch,
        .value = m_pickerQuery,
        .placeholder = i18n::tr(m_rulePicker ? "settings.window.search" : "settings.bindings.search-actions"),
        .controlHeight = 38,
        .clearButtonEnabled = true,
        .flexGrow = 1,
        .onChange =
            [this, refresh](const auto& query) {
              m_pickerQuery = query;
              refresh();
            },
        .onSubmit =
            [this](const auto&) {
              if (m_rulePicker) {
                const auto options = ruleOptions(*m_rulePicker, m_pickerQuery, m_ruleCategory);
                if (!options.empty()) {
                  const auto exact = std::ranges::find(
                      options, StringUtils::normalizeForSearch(m_pickerQuery),
                      [](const Setting* field) { return StringUtils::normalizeForSearch(field->title()); }
                  );
                  returnToRule(exact == options.end() ? options.front() : *exact);
                }
                return;
              }
              auto matches = matchingActions(m_pickerQuery, m_actionCategory);
              if (!matches.empty()) {
                returnToBinding(matches.front());
              }
            },
    });
    search->setSubmitOnEnter(true);
    filter->addChild(std::move(search));
    if (m_rulePicker == RuleSection::Changes) {
      StringList groups{""}, names{i18n::tr("settings.rules.all-groups")};
      for (const auto* field : ruleOptions(RuleSection::Changes)) {
        if (groups.back() != field->group) {
          groups.push_back(field->group);
          names.push_back(i18n::tr("settings.navigation.groups." + field->group));
        }
      }
      if (groups.size() > 2) {
        filter->addChild(
            ui::select({
                .options = std::move(names),
                .selectedIndex = static_cast<std::size_t>(std::ranges::find(groups, m_ruleCategory) - groups.begin()),
                .controlHeight = 38,
                .width = 210,
                .height = 38,
                .onSelectionChanged = [this, groups, refresh](std::size_t i, std::string_view) {
                  m_ruleCategory = groups.at(i);
                  refresh();
                },
            })
        );
      }
    } else if (!m_rulePicker) {
      StringList groups{"All"};
      for (const auto& action : actions()) {
        if (!std::ranges::contains(groups, action.group)) {
          groups.push_back(action.group);
        }
      }
      filter->addChild(
          ui::select({
              .options = optionLabels(groups),
              .selectedIndex =
                  static_cast<std::size_t>(std::distance(groups.begin(), std::ranges::find(groups, m_actionCategory))),
              .controlHeight = 38,
              .width = 180,
              .height = 38,
              .onSelectionChanged = [this, groups, refresh](std::size_t i, std::string_view) {
                m_actionCategory = groups.at(i);
                refresh();
              },
          })
      );
    }
    place(dialog, std::move(filter), 16, 62);

    auto results = std::make_unique<ScrollView>();
    results->setSize(w, dialog.height() - 121);
    results->setScrollbarVisible(true);
    results->setReserveScrollbarGutter(true);
    results->content()->setAlign(FlexAlign::Stretch);
    results->content()->setPadding(2);
    results->content()->setGap(m_rulePicker ? 0 : 16);
    m_pickerResults = place(dialog, std::move(results), 16, 110);
    refreshOptionResults();
    if (m_rulePicker) {
      LayoutConstraints constraints;
      constraints.setExactWidth(m_pickerResults->contentViewportWidth(true));
      const auto contentHeight = m_pickerResults->content()->measure(renderer, constraints).height;
      const auto height = std::min(m_pickerResults->height(), contentHeight + 2 * m_pickerResults->viewportPaddingV());
      m_pickerResults->setSize(w, height);
      dialog.setSize(dialog.width(), height + 121);
    }
  }

  void SettingsWindow::refreshOptionResults() {
    m_pickerResultsDirty = false;
    auto& list = *m_pickerResults->content();
    while (!list.children().empty()) {
      list.removeChild(list.children().back().get());
    }
    auto colors = Button::defaultPalette(ButtonVariant::Ghost);
    colors.hover.label = colorSpecFromRole(ColorRole::OnPrimary);
    auto option = [&](std::string_view title, std::string_view subtitle, std::function<void()> choose,
                      std::string_view tooltip = {}) {
      auto item = ui::button({
          .contentAlign = ButtonContentAlign::Start,
          .variant = ButtonVariant::Ghost,
          .customPalette = colors,
          .paddingV = 9,
          .paddingH = 10,
          .gap = 4,
          .onClick = std::move(choose),
      });
      item->setTabStop(true);
      // Button animates the foreground of its direct label children with the fill.
      item->setDirection(FlexDirection::Vertical);
      item->setAlign(FlexAlign::Stretch);
      item->addChild(
          text(title, 14, ColorRole::OnSurface, subtitle.empty() ? FontWeight::Medium : FontWeight::SemiBold, 0)
      );
      if (!subtitle.empty()) {
        item->addChild(text(subtitle, 13));
      }
      if (!tooltip.empty()) {
        item->setTooltip(tooltip);
      }
      return item;
    };
    if (m_rulePicker) {
      const auto options = ruleOptions(*m_rulePicker, m_pickerQuery, m_ruleCategory);
      const bool grouped = !options.empty() && options.front()->group != options.back()->group;
      std::string_view category;
      for (const auto* field : options) {
        if (grouped && category != field->group) {
          auto heading = column(0);
          heading->setPadding(category.empty() ? 0 : 14, 10, 4, 10);
          heading->addChild(
              text(i18n::tr("settings.navigation.groups." + field->group), 15, ColorRole::Primary, FontWeight::SemiBold)
          );
          list.addChild(std::move(heading));
          category = field->group;
        }
        list.addChild(option(field->title(), field->description(), [this, field] { returnToRule(field); }));
      }
    } else {
      Flex* group = nullptr;
      std::string_view category;
      for (const auto* action : matchingActions(m_pickerQuery, m_actionCategory)) {
        if (!group || category != action->group) {
          category = action->group;
          group = &optionGroup(list, m_actionCategory == "All" ? optionLabel(category) : "");
        }
        group->addChild(option(action->title(), {}, [this, action] { returnToBinding(action); }, action->name));
      }
    }
    if (list.children().empty()) {
      list.addChild(text(
          i18n::tr(m_rulePicker ? "settings.search.empty" : "settings.bindings.no-actions"), 14,
          ColorRole::OnSurfaceVariant
      ));
    }
    m_pickerResults->requestScrollToOffset(0);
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
