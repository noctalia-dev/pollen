#include "app/settings_window.h"
#include "core/input/key_symbols.h"
#include "i18n/i18n.h"
#include "render/render_context.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/select.h"
#include "ui/controls/virtual_grid_view.h"
#include "ui/ui_parts.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <glib.h>
#include <unistd.h>

namespace pollen {
  using namespace parts;
  namespace fs = std::filesystem;

  bool SettingsWindow::pickerOpen() const { return !std::holds_alternative<std::monostate>(m_modal); }

  void SettingsWindow::closePicker() {
    m_dispatcher.setFocus(nullptr);
    if (activeKeybind() || activeRuleModal() || m_model.ruleDraft) {
      clearFeedback();
    }
    m_modal = std::monostate{};
    m_model.ruleDraft.reset();
    if (m_rules.hasFields()) {
      m_listPicker.clear();
      m_rules.clear();
    }
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::buildPicker(Renderer& renderer) {
    m_dropdown.closeSelectDropdown();
    if (m_model.ruleDraft && m_pickerResults && !m_pickerSearch) {
      m_rules.setScroll(m_pickerResults->scrollOffset());
    }
    if (m_pickerOverlay) {
      m_dispatcher.setFocus(nullptr);
      m_root->removeChild(m_pickerOverlay);
    }
    m_pickerOverlay = nullptr;
    m_pickerSearch = nullptr;
    m_pickerResults = nullptr;
    m_display.clearCountdown();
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
    const bool keybind = activeKeybind() != nullptr;
    const bool rule = activeRuleModal() != nullptr;
    const bool optionPicker = browsingActions() || activeRulePicker().has_value();
    const bool scratchpad = activeScratchpadPrompt() != nullptr;
    const bool editor = keybind || rule;
    const float dw = std::min(w - 48, keybind ? 710.F : rule ? 704.F : (scratchpad || preview) ? 480.F : 620.F);
    const float pickerHeight = keybind ? 850.F : rule ? 660.F : preview ? 174.F : scratchpad ? 250.F : 540.F;
    const float dh = editingKeybind() ? h - 48 : std::min(h - 48, pickerHeight);
    auto dialog = box(editor ? ColorRole::Surface : ColorRole::SurfaceContainerLow, dw, dh, Style::radiusXl);
    dialog->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
    auto shield = std::make_unique<InputArea>();
    auto* backdrop = shield.get();
    shield->setOnClick([](const auto&) {});
    dialog->addChild(std::move(shield));
    auto header = row(Style::spaceSm);
    const float inset = editor ? 22 : 16;
    header->setSize(dw - 2 * inset, Style::controlHeightLg);
    std::string title;
    if (optionPicker) {
      auto back = button(
          "", "arrow-left",
          [this] {
            if (activeRulePicker()) {
              m_rules.returnFromPicker();
            } else {
              m_keybinds.returnFromPicker();
            }
          },
          ButtonVariant::Ghost, Style::controlHeight
      );
      back->setTooltip(i18n::tr("settings.window.back"));
      header->addChild(std::move(back));
      title = activeRulePicker()
          ? i18n::tr(
                *activeRulePicker() == RuleSection::Conditions ? "settings.rules.condition" : "settings.rules.effect"
            )
          : i18n::tr("settings.keybinds.choose");
    } else if (keybind) {
      header->addChild(icon("keyboard", Style::fontSizeHeader * 1.15F));
      title = i18n::tr(m_keybinds.index() ? "settings.keybinds.edit" : "settings.keybinds.add");
    } else if (rule) {
      header->addChild(icon("list-details", Style::fontSizeHeader * 1.15F));
      const bool edit = m_model.ruleDraft->index.has_value();
      title = collectionKind(m_model.ruleDraft->page) == CollectionKind::LayerRules
          ? i18n::tr(edit ? "settings.rules.edit-layer" : "settings.rules.add-layer")
          : i18n::tr(edit ? "settings.rules.edit-window" : "settings.rules.add-window");
    } else if (preview) {
      header->addChild(icon("device-desktop", Style::fontSizeHeader * 1.15F));
      title = i18n::tr("settings.displays.keep-question");
    } else if (scratchpad) {
      header->addChild(icon("layers-subtract", Style::fontSizeHeader * 1.15F));
      title = i18n::tr("settings.scratchpads.choose");
    } else if (const auto* files = activeFiles()) {
      header->addChild(icon("folder", Style::fontSizeHeader * 1.15F));
      title = files->field->title();
    } else {
      header->addChild(icon("apps", Style::fontSizeHeader * 1.15F));
      title = i18n::tr("settings.widgets.add");
    }
    header->addChild(text(title, Style::fontSizeHeader, ColorRole::OnSurface, FontWeight::SemiBold));
    header->addChild(ui::spacer());
    if (!preview) {
      auto close = button("", "x", [this] { closePicker(); }, ButtonVariant::Ghost, Style::controlHeight);
      close->setTooltip(i18n::tr("common.close"));
      header->addChild(std::move(close));
    }
    place(*dialog, std::move(header), inset, 12);
    if (optionPicker) {
      addOptionPicker(*dialog, renderer);
    } else if (editor) {
      addEditor(*dialog, renderer);
    } else if (preview) {
      m_display.addConfirmation(*dialog);
    } else if (scratchpad) {
      addScratchpadPicker(*dialog);
    } else if (activeFiles()) {
      addFilePicker(*dialog);
    } else {
      m_widgets.addPicker(*dialog);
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
    auto footer = row(Style::spaceSm);
    footer->setSize(w, Style::controlHeightLg);
    footer->addChild(ui::spacer());
    footer->addChild(
        button(i18n::tr("common.cancel"), "", [this] { closePicker(); }, ButtonVariant::Outline, Style::controlHeight)
    );
    auto save = button(
        i18n::tr(m_model.ruleDraft ? "settings.rules.save" : "settings.keybinds.save"), "check",
        [this] {
          if (m_model.ruleDraft) {
            m_rules.save();
          } else {
            m_keybinds.save();
          }
        },
        ButtonVariant::Primary, Style::controlHeight
    );
    save->setTooltip(i18n::tr(m_model.ruleDraft ? "settings.rules.save-hint" : "settings.keybinds.save-hint"));
    footer->addChild(std::move(save));

    auto body = ui::scrollView({.scrollbarVisible = true, .viewportPaddingH = 0, .viewportPaddingV = 0});
    auto& content = *body->content();
    content.setAlign(FlexAlign::Stretch);
    content.setPadding(Style::spaceSm, Style::spaceSm, m_model.ruleDraft ? Style::spaceMd : Style::spaceSm, 2);
    content.setGap(m_model.ruleDraft ? 18 : 14);
    if (m_model.ruleDraft) {
      body->requestScrollToOffset(m_rules.scroll());
      m_rules.addSection(*body, RuleSection::Conditions);
      m_rules.addSection(*body, RuleSection::Changes);
    } else {
      m_keybinds.addEditor(*body, std::min(380.F, w * .60F));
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
    auto filter = row(Style::spaceSm);
    filter->setSize(w, Style::controlHeight);
    auto refresh = [this] {
      m_pickerResultsDirty = true;
      m_surface.requestLayout();
    };
    auto search = ui::input({
        .out = &m_pickerSearch,
        .value = m_pickerQuery,
        .placeholder = i18n::tr(activeRulePicker() ? "settings.window.search" : "settings.keybinds.search-actions"),
        .controlHeight = Style::controlHeight,
        .clearButtonEnabled = true,
        .flexGrow = 1,
        .onChange =
            [this, refresh](const auto& query) {
              m_pickerQuery = query;
              refresh();
            },
        .onSubmit =
            [this](const auto&) {
              if (const auto rulePicker = activeRulePicker()) {
                const auto options = m_rules.options(*rulePicker, m_pickerQuery, m_rules.category());
                if (!options.empty()) {
                  const auto exact = std::ranges::find(
                      options, StringUtils::normalizeForSearch(m_pickerQuery),
                      [](const Setting* field) { return StringUtils::normalizeForSearch(field->title()); }
                  );
                  m_rules.returnFromPicker(exact == options.end() ? options.front() : *exact);
                }
                return;
              }
              auto matches = matchingActions(m_pickerQuery, m_keybinds.actionCategory());
              if (!matches.empty()) {
                m_keybinds.returnFromPicker(matches.front());
              }
            },
    });
    search->setSubmitOnEnter(true);
    filter->addChild(std::move(search));
    if (activeRulePicker() == RuleSection::Changes) {
      StringList groups{""}, names{i18n::tr("settings.rules.all-groups")};
      for (const auto* field : m_rules.options(RuleSection::Changes)) {
        if (groups.back() != field->group) {
          groups.push_back(field->group);
          names.push_back(i18n::tr("settings.navigation.groups." + field->group));
        }
      }
      if (groups.size() > 2) {
        filter->addChild(
            ui::select({
                .options = std::move(names),
                .selectedIndex =
                    static_cast<std::size_t>(std::ranges::find(groups, m_rules.category()) - groups.begin()),
                .controlHeight = Style::controlHeight,
                .width = 210,
                .height = Style::controlHeight,
                .onSelectionChanged = [this, groups, refresh](std::size_t i, std::string_view) {
                  m_rules.setCategory(groups.at(i));
                  refresh();
                },
            })
        );
      }
    } else if (!activeRulePicker()) {
      StringList groups{"All"};
      for (const auto& action : actions()) {
        if (!std::ranges::contains(groups, action.group)) {
          groups.push_back(action.group);
        }
      }
      filter->addChild(
          ui::select({
              .options = optionLabels(groups),
              .selectedIndex = static_cast<std::size_t>(
                  std::distance(groups.begin(), std::ranges::find(groups, m_keybinds.actionCategory()))
              ),
              .controlHeight = Style::controlHeight,
              .width = 180,
              .height = Style::controlHeight,
              .onSelectionChanged = [this, groups, refresh](std::size_t i, std::string_view) {
                m_keybinds.setActionCategory(groups.at(i));
                refresh();
              },
          })
      );
    }
    place(dialog, std::move(filter), 16, 62);

    auto results = ui::scrollView({
        .scrollbarVisible = true,
        .width = w,
        .height = dialog.height() - 121,
        .configure = [this](ScrollView& view) {
          view.setReserveScrollbarGutter(true);
          view.content()->setAlign(FlexAlign::Stretch);
          view.content()->setPadding(2);
          view.content()->setGap(activeRulePicker() ? 0 : 16);
        },
    });
    m_pickerResults = place(dialog, std::move(results), 16, 110);
    refreshOptionResults();
    if (activeRulePicker()) {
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
          .paddingV = Style::spaceSm,
          .paddingH = Style::spaceSm,
          .gap = Style::spaceXs,
          .onClick = std::move(choose),
      });
      item->setTabStop(true);
      // Button animates the foreground of its direct label children with the fill.
      item->setDirection(FlexDirection::Vertical);
      item->setAlign(FlexAlign::Stretch);
      item->addChild(text(
          title, Style::fontSizeBody, ColorRole::OnSurface,
          subtitle.empty() ? FontWeight::Medium : FontWeight::SemiBold, 0
      ));
      if (!subtitle.empty()) {
        item->addChild(text(subtitle, Style::fontSizeCaption));
      }
      if (!tooltip.empty()) {
        item->setTooltip(tooltip);
      }
      return item;
    };
    if (const auto rulePicker = activeRulePicker()) {
      const auto options = m_rules.options(*rulePicker, m_pickerQuery, m_rules.category());
      const bool grouped = !options.empty() && options.front()->group != options.back()->group;
      std::string_view category;
      for (const auto* field : options) {
        if (grouped && category != field->group) {
          auto heading = column(0);
          heading->setPadding(category.empty() ? 0 : 14, 10, 4, 10);
          heading->addChild(text(
              i18n::tr("settings.navigation.groups." + field->group), Style::fontSizeTitle, ColorRole::Primary,
              FontWeight::SemiBold
          ));
          list.addChild(std::move(heading));
          category = field->group;
        }
        list.addChild(option(field->title(), field->description(), [this, field] { m_rules.returnFromPicker(field); }));
      }
    } else {
      Flex* group = nullptr;
      std::string_view category;
      for (const auto* action : matchingActions(m_pickerQuery, m_keybinds.actionCategory())) {
        if (!group || category != action->group) {
          category = action->group;
          group = &optionGroup(list, m_keybinds.actionCategory() == "All" ? optionLabel(category) : "");
        }
        group->addChild(
            option(action->title(), {}, [this, action] { m_keybinds.returnFromPicker(action); }, action->name)
        );
      }
    }
    if (list.children().empty()) {
      list.addChild(text(
          i18n::tr(activeRulePicker() ? "settings.search.empty" : "settings.keybinds.no-actions"), Style::fontSizeBody,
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
        setRadius(Style::radiusLg);
        glyph = place(*this, icon("folder", Style::fontSizeHeader * 1.6F), 0, 17);
        thumbnail = place(*this, ui::image({.radius = Style::radiusMd, .width = 78, .height = 56}), 0, 5);
        auto label = text("", Style::fontSizeCaption);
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
    if (field.effects & Effect::Avatar) {
      m_failedPhoto.clear();
      change(setting("profile.portrait"), std::string(path.empty() ? "Initials" : "Photo"));
    } else {
      requestBody(true);
    }
  }

  std::unique_ptr<Node> SettingsWindow::pathControl(const Setting& field, float width, bool active) {
    auto controls = row(Style::spaceSm);
    controls->addChild(
        ui::input({
            .value = std::get<std::string>(m_model.get(field)),
            .placeholder = field.path == PathKind::Directory ? i18n::tr("settings.picker.folder-path")
                                                             : i18n::tr("settings.picker.file-path"),
            .fontSize = Style::fontSizeCaption,
            .enabled = active,
            .width = width - 105,
            .height = Style::controlHeight,
            .onSubmit =
                [this, &field](const std::string& path) {
                  if (std::get<std::string>(m_model.get(field)) != path || (!path.empty() && path == m_failedPhoto)) {
                    applyPath(field, path);
                  }
                },
            .submitOnFocusLoss = true,
            .configure =
                [&field](Input& control) {
                  control.inputArea()->setTabFocusKey(field.id);
                  control.setSubmitOnEnter(true);
                },
        })
    );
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
    if (field.path != PathKind::Directory) {
      path = path.parent_path();
    }
    std::error_code ec;
    if (!path.is_absolute()
        || !fs::is_directory(path, ec)
        || access(path.c_str(), R_OK | X_OK) != 0
        || (!field.avoidDir.empty() && path == field.avoidDir)) {
      const auto pictures = FileUtils::defaultPicturesDirectory();
      path = field.path == PathKind::Image && fs::is_directory(pictures, ec) ? pictures : fs::path(g_get_home_dir());
    }
    m_modal = FilePicker{&field, path, false, {}};
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::browseTo(fs::path path) {
    auto* files = activeFiles();
    if (!files) {
      return;
    }
    auto& browser = *files;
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
    } else if (accepts(browser.field->path, path) && fs::is_regular_file(path, ec) && access(path.c_str(), R_OK) == 0) {
      applyPath(*browser.field, path.string());
      closePicker();
      return;
    } else {
      browser.error = i18n::tr("settings.picker.open-error");
    }
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::addFilePicker(Box& dialog) {
    const auto& browser = *activeFiles();
    const auto kind = browser.field->path;
    const float w = dialog.width(), h = dialog.height();
    auto toolbar = row(Style::spaceXs);
    auto up = button("", "arrow-up", [this] {
      if (const auto* files = activeFiles()) {
        browseTo(files->directory.parent_path());
      }
    });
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
    toolbar->addChild(
        ui::input({
            .out = &m_pickerSearch,
            .value = browser.directory.string(),
            .fontSize = Style::fontSizeCaption,
            .width = w - 208,
            .height = Style::controlHeight,
            .onSubmit = [this](const std::string& value) { browseTo(value); },
            .configure = [](Input& control) { control.setSubmitOnEnter(true); },
        })
    );
    auto hidden = button("", browser.hidden ? "eye" : "eye-off", [this] {
      if (auto* files = activeFiles()) {
        files->hidden = !files->hidden;
        m_pickerDirty = true;
        m_surface.requestLayout();
      }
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
          Style::fontSizeBody, ColorRole::OnSurfaceVariant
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
    auto footer = row(Style::spaceSm);
    footer->setSize(w - 32, Style::controlHeight);
    const auto hint = kind == PathKind::Image ? i18n::tr("settings.picker.image")
        : kind == PathKind::Palette           ? i18n::tr("settings.picker.palette")
                                              : i18n::tr("settings.picker.current");
    footer->addChild(text(
        browser.error.empty() ? hint : browser.error, Style::fontSizeCaption,
        browser.error.empty() ? ColorRole::OnSurfaceVariant : ColorRole::Error
    ));
    footer->addChild(ui::spacer());
    footer->addChild(button(i18n::tr("common.cancel"), "", [this] { closePicker(); }, ButtonVariant::Outline));
    if (kind == PathKind::Directory) {
      auto use = button(
          i18n::tr("settings.picker.select"), "check",
          [this] {
            if (const auto* files = activeFiles()) {
              applyPath(*files->field, files->directory.string());
              closePicker();
            }
          },
          ButtonVariant::Primary
      );
      use->setEnabled(!ec);
      footer->addChild(std::move(use));
    }
    place(dialog, std::move(footer), 16, h - 53);
  }
} // namespace pollen
