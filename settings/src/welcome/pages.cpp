#include "features/pages/preview.h"
#include "model/setting_options.h"
#include "ui/controls/image.h"
#include "ui/controls/scroll_view.h"
#include "ui/ui_parts.h"
#include "welcome/window.h"

#include <algorithm>
#include <linux/input-event-codes.h>

namespace pollen {
  namespace {
    using namespace parts;
    auto caption(
        const std::string& value, float size, ColorRole role = ColorRole::OnSurface,
        FontWeight weight = FontWeight::Normal
    ) {
      auto label = text(value, size, role, weight, 2);
      label->setTextAlign(TextAlign::Center);
      return label;
    }

    auto centeredRow(float width, float height, float gap = 0) {
      auto line = row(gap);
      line->setJustify(FlexJustify::Center);
      line->setSize(width, height);
      return line;
    }

    auto mark(Renderer& renderer, float size) {
      auto logo = ui::image({.width = size, .height = size});
      setIllustration(renderer, *logo, "pollen-mark.svg", static_cast<int>(size * 2));
      return logo;
    }
  } // namespace

  void WelcomeWindow::welcome(Renderer& renderer, float w, float h) {
    const float banner = std::min(w * .40F, h * .51F);
    const float size = w * .131F;
    auto image = ui::image({.fit = ImageFit::Cover, .width = w, .height = banner});
    setIllustration(renderer, *image, "banners/welcome.svg", static_cast<int>(w * 2));
    const float top = std::max(0.F, (h - banner - 200) * .28F);
    place(*m_root, std::move(image), 0, top);
    place(*m_root, mark(renderer, size), (w - size) / 2, top + (banner - size) / 2);
    auto body = column(10);
    body->setJustify(FlexJustify::Center);
    body->setSize(w, h - banner);
    body->addChild(caption(i18n::tr("settings.welcome.title"), 32, ColorRole::OnSurface, FontWeight::Bold));
    body->addChild(caption(
        m_error.empty() ? i18n::tr("settings.welcome.intro") : m_error, 15,
        m_error.empty() ? ColorRole::OnSurfaceVariant : ColorRole::Error
    ));
    auto primary = centeredRow(w, 56);
    primary->setPadding(14, 0, 0, 0);
    primary->addChild(
        ui::button(
            {.text = i18n::tr(m_ready ? "settings.welcome.start" : "settings.window.retry"),
             .font = TextFont{.size = 15, .weight = FontWeight::SemiBold},
             .controlHeight = 42,
             .variant = ButtonVariant::Primary,
             .minWidth = 188,
             .onClick = [this] { advance(); }}
        )
    );
    body->addChild(std::move(primary));
    auto skip = centeredRow(w, 32);
    skip->addChild(button(i18n::tr("settings.welcome.skip"), "", [this] { finish(true); }, ButtonVariant::Ghost, 32));
    body->addChild(std::move(skip));
    place(*m_root, std::move(body), 0, banner);
  }

  void WelcomeWindow::build(Renderer& renderer, float w, float h) {
    if (m_step == Step::Welcome) {
      welcome(renderer, w, h);
    } else {
      auto previous = button(i18n::tr("settings.welcome.back"), "chevron-left", [this] {
        go(static_cast<Step>(static_cast<int>(m_step) - 1));
      });
      place(*m_root, std::move(previous), 20, 15);
      const float footer = h - 76;
      auto dots = centeredRow(w, 36, 7);
      dots->setHitTestVisible(false);
      for (int i = 1; i <= 4; ++i) {
        const bool current = i == static_cast<int>(m_step);
        dots->addChild(
            ui::box(
                {.fill = colorSpecFromRole(current ? ColorRole::Primary : ColorRole::OutlineVariant),
                 .radius = 3,
                 .width = current ? 22.F : 6.F,
                 .height = 6}
            )
        );
      }
      place(*m_root, std::move(dots), 0, 16);
      const float width = std::min(w - 64, 562.F);
      auto scroll = ui::scrollView({.viewportPaddingH = 0, .viewportPaddingV = 0, .width = w, .height = footer - 68});
      auto& content = *scroll->content();
      content.setAlign(FlexAlign::Stretch);
      content.setGap(14);
      content.setPadding(10, (w - width) / 2, 14, (w - width) / 2);
      page(content, renderer, width, scroll->height());
      if (!m_error.empty()) {
        content.addChild(caption(m_error, 14, ColorRole::Error));
      }
      auto* panel = place(*m_root, std::move(scroll), 0, 68);
      if (m_transition) {
        m_animations.animate(
            0, 1, 240, Easing::EaseOutCubic,
            [panel](float t) {
              panel->setOpacity(t);
              panel->setPosition(0, 68 + 12 * (1 - t));
            },
            {}, panel
        );
      }
      auto actions = row();
      actions->setSize(w - 56, 48);
      actions->addChild(button(i18n::tr("settings.welcome.skip"), "", [this] { finish(true); }));
      actions->addChild(ui::spacer());
      actions->addChild(
          ui::button(
              {.text = i18n::tr(m_step == Step::Finish ? "settings.welcome.finish" : "settings.welcome.next"),
               .controlHeight = 40,
               .variant = ButtonVariant::Primary,
               .minWidth = 132,
               .onClick = [this] { advance(); }}
          )
      );
      place(*m_root, std::move(actions), 28, footer + 6);
    }
    auto drag = ui::inputArea({.width = w - 212, .height = 56});
    drag->setOnPress([this](const InputArea::PointerData& p) {
      if (p.pressed && p.button == BTN_LEFT) {
        m_surface.beginMove(p.serial);
      }
    });
    place(*m_root, std::move(drag), 106, 0);
    auto close = button("", "x", [this] { m_surface.close(); }, ButtonVariant::Ghost, 32);
    close->setTooltip(i18n::tr("common.close"));
    place(*m_root, std::move(close), w - 48, 16);
  }

  std::unique_ptr<Box>
  WelcomeWindow::badge(Renderer& renderer, std::string_view glyph, ColorRole background, float height) {
    constexpr float width = 176;
    auto frame = box(background, width, height);
    auto art = ui::image({.fit = ImageFit::Contain, .width = width, .height = height});
    setIllustration(renderer, *art, "banners/badge.svg", 352);
    place(*frame, std::move(art), 0, 0);
    const auto size = height * .42F;
    place(*frame, icon(glyph, size), (width - size) / 2, (height - size) / 2);
    return frame;
  }

  void WelcomeWindow::page(Flex& content, Renderer& renderer, float width, float height) {
    const auto title = [&](std::string_view key, std::string_view glyph) {
      if (!glyph.empty()) {
        auto top = centeredRow(width, 76);
        top->addChild(badge(renderer, glyph, ColorRole::SurfaceContainerLow, 76));
        content.addChild(std::move(top));
      }
      content.addChild(
          caption(i18n::tr("settings.welcome." + std::string(key)), 26, ColorRole::OnSurface, FontWeight::Bold)
      );
      content.addChild(
          caption(i18n::tr("settings.welcome." + std::string(key) + "-hint"), 14, ColorRole::OnSurfaceVariant)
      );
    };
    switch (m_step) {
    case Step::Welcome:
      break;
    case Step::Language: {
      title("language", "language");
      auto fields = card(16, 6);
      language(*fields, width - 32);
      keyboardLayout(*fields, width - 32);
      content.addChild(std::move(fields));
      break;
    }
    case Step::Location: {
      title("location", "map-pin");
      auto fields = card(16, 4);
      auto locate = fieldRow(i18n::tr("settings.welcome.auto"), i18n::tr("settings.welcome.auto-hint"));
      const bool automatic = enabled(m_model, "location.auto_locate");
      locate->addChild(ui::toggle({.checkedImmediate = automatic, .onChange = [this](bool on) {
                                     m_model.set(setting("location.auto_locate"), on);
                                     rebuild();
                                   }}));
      fields->addChild(std::move(locate));
      if (!automatic) {
        auto city = fieldRow(i18n::tr("settings.welcome.city"));
        city->addChild(
            ui::input(
                {.value = selected(m_model, "location.address"),
                 .placeholder = i18n::tr("settings.welcome.optional"),
                 .width = width * .53F,
                 .onChange = [this](const std::string& value) { m_model.set(setting("location.address"), value); }}
            )
        );
        fields->addChild(std::move(city));
      }
      segments(*fields, "weather.unit");
      content.addChild(std::move(fields));
      break;
    }
    case Step::Appearance:
      title("appearance", {});
      appearance(content, renderer, width, height);
      break;
    case Step::Finish: {
      title("ready", "circle-check");
      auto summary = card(16, 8);
      const auto add = [&](const std::string& name, const std::string& value) {
        auto line = row(8);
        line->addChild(text(name, 14, ColorRole::OnSurfaceVariant));
        line->addChild(ui::spacer());
        auto label = text(value, 14, ColorRole::OnSurface, FontWeight::SemiBold);
        label->setMaxWidth(width * .54F);
        label->setEllipsize(TextEllipsize::Middle);
        line->addChild(std::move(label));
        summary->addChild(std::move(line));
      };
      const auto choice = [&](std::string_view id) {
        const auto& field = setting(id);
        const auto options = settingOptions(m_model, field, {});
        add(field.title(), options.labels.at(options.selected));
      };
      choice("shell.lang");
      add(setting("input.keyboard.layout").title(), keyboardLabel());
      const auto city = selected(m_model, "location.address");
      add(i18n::tr("settings.welcome.city"),
          enabled(m_model, "location.auto_locate") ? i18n::tr("settings.welcome.automatic")
                                                   : (city.empty() ? i18n::tr("settings.welcome.unset") : city));
      choice("weather.unit");
      choice("theme.mode");
      add(i18n::tr("settings.welcome.wallpaper"), wallpaperName());
      content.addChild(std::move(summary));
      break;
    }
    }
  }

  void WelcomeWindow::language(Flex& content, float width) {
    const auto& field = setting("shell.lang");
    auto choices = settingOptions(m_model, field, {});
    auto line = fieldRow(field.title());
    line->addChild(
        ui::select(
            {.options = std::move(choices.labels),
             .selectedIndex = choices.selected,
             .enabled = m_model.supported(field) && m_desktop.writable(),
             .width = width * .53F,
             .height = Style::controlHeight,
             .onSelectionChanged = [this, &field, values = std::move(choices.values)](std::size_t i, std::string_view) {
               m_model.set(field, values.at(i));
             }}
        )
    );
    content.addChild(std::move(line));
  }

  void WelcomeWindow::segments(Flex& content, std::string_view id) {
    const auto& field = setting(id);
    auto choices = settingOptions(m_model, field, {});
    std::vector<ui::SegmentedOption> options;
    for (const auto& label : choices.labels) {
      options.push_back({.label = label});
    }
    auto control = ui::segmented(
        {.options = std::move(options),
         .selectedIndex = choices.selected,
         .compact = true,
         .onChange = [this, &field, values = std::move(choices.values)](std::size_t i) {
           m_model.set(field, values.at(i));
           if (field.id == "theme.mode") {
             previewTheme();
           }
         }}
    );
    if (id == "theme.mode") {
      content.addChild(std::move(control));
      return;
    }
    auto line = fieldRow(field.title());
    line->addChild(std::move(control));
    content.addChild(std::move(line));
  }

  void WelcomeWindow::previewTheme() {
    const auto mode = selected(m_model, "theme.mode");
    m_theme(mode == "Light", mode == "Automatic" || mode == m_initialMode ? m_desktop.palette() : nlohmann::json{});
    rebuild();
  }
} // namespace pollen
