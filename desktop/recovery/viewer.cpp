#include "recovery/viewer.h"

#include "core/files/file_chooser.h"
#include "core/input/key_symbols.h"
#include "i18n/i18n.h"
#include "prompt/loop.h"
#include "ui/builders.h"
#include "util/string_utils.h"
#include "wayland/clipboard.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace pollen::desktop::recovery {
  namespace {
    const TextFont kReportFont{.size = 13.F, .family = "monospace"};

    LayerSurfaceConfig viewerConfig(WaylandConnection& connection, bool empty) {
      auto width = empty ? 456 : 760;
      auto height = empty ? 180 : 520;
      for (const auto& output : connection.outputs()) {
        if (output.hasUsableGeometry()) {
          width = std::min(width, output.effectiveLogicalWidth() - 32);
          height = std::min(height, output.effectiveLogicalHeight() - 32);
        }
      }
      return {
          .nameSpace = "pollen-desktop-recovery",
          .layer = LayerShellLayer::Overlay,
          .width = static_cast<std::uint32_t>(std::max(320, width)),
          .height = static_cast<std::uint32_t>(std::max(180, height)),
          .exclusiveZone = -1,
          .keyboard = LayerShellKeyboard::Exclusive
      };
    }
  } // namespace

  void Viewer::run(WaylandConnection& connection, bool standalone, const bool& restart) {
    auto& clipboard = connection.extension<Clipboard>();
    auto reports = readReports();
    std::size_t index = 0;
    float offset = 0.F;
    std::string feedback;
    bool error = false;
    while (!restart) {
      {
        Viewer viewer(connection, reports, index, standalone);
        if (offset > 0.F) {
          viewer.m_list->scrollView().requestScrollToOffset(offset);
        }
        if (!feedback.empty()) {
          viewer.status(feedback, error);
        }
        prompt::run(connection, [&] { return !restart && viewer.m_action == Action::Reading; }, nullptr, &clipboard);
        if (restart || viewer.m_action != Action::Save) {
          return;
        }
        index = viewer.m_index;
        offset = viewer.m_list->scrollView().scrollOffset();
      }

      // Release the exclusive layer before the desktop portal opens a normal window.
      // Keep listening for a terminal restart while the user chooses a folder.
      std::optional<FileChooser::Result> result;
      FileChooser chooser;
      chooser.open({.title = i18n::tr("recovery.folder"), .directory = true}, [&](FileChooser::Result selection) {
        result = std::move(selection);
      });
      prompt::run(connection, [&] { return !restart && !result; }, nullptr, &clipboard);
      if (restart || !result) {
        return;
      }
      feedback.clear();
      error = false;
      if (result->status == FileChooser::Status::Selected) {
        try {
          const auto path = saveReport(result->path, reports.newestFirst[index].text);
          feedback = i18n::tr("recovery.saved", "file", path.filename().string());
        } catch (const std::exception&) {
          feedback = i18n::tr("recovery.save-error");
          error = true;
        }
      } else if (result->status == FileChooser::Status::Failed) {
        feedback = i18n::tr("recovery.selector-error");
        error = true;
      }
    }
  }

  Viewer::Viewer(WaylandConnection& connection, Reports& reports, std::size_t index, bool standalone)
      : RecoveryPanel(connection, viewerConfig(connection, reports.newestFirst.empty())), m_reports(reports) {
    auto heading = ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceMd},
        ui::glyph({.glyph = "file-text", .glyphSize = 24.F, .color = colorSpecFromRole(ColorRole::Primary)}),
        ui::label(
            {.text = i18n::tr("recovery.reports"),
             .font = {.size = 19.F, .weight = FontWeight::Bold},
             .color = colorSpecFromRole(ColorRole::OnSurface),
             .flexGrow = 1.F}
        )
    );
    if (reports.newestFirst.size() > 1) {
      heading->addChild(
          ui::button(
              {.out = &m_previous,
               .glyph = "chevron-left",
               .controlHeight = 32.F,
               .variant = ButtonVariant::Ghost,
               .onClick = [this] { select(m_index - 1); }}
          )
      );
      heading->addChild(ui::label({.out = &m_count, .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}));
      heading->addChild(
          ui::button(
              {.out = &m_next,
               .glyph = "chevron-right",
               .controlHeight = 32.F,
               .variant = ButtonVariant::Ghost,
               .onClick = [this] { select(m_index + 1); }}
          )
      );
    }
    auto root = ui::column(
        {.align = FlexAlign::Stretch,
         .gap = Style::spaceMd,
         .padding = 20.F,
         .fill = m_connection.materials() ? clearColorSpec() : colorSpecFromRole(ColorRole::Surface),
         .styleRadius = Style::radiusXl},
        std::move(heading)
    );
    Button* back = nullptr;
    auto actions = ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceSm},
        ui::button(
            {.out = &back,
             .text = i18n::tr(standalone ? "recovery.close" : "recovery.back"),
             .controlHeight = 36.F,
             .variant = ButtonVariant::Outline,
             .onClick = [this] { close(); }}
        ),
        ui::spacer()
    );
    if (reports.newestFirst.empty()) {
      root->addChild(
          ui::label(
              {.text = i18n::tr(reports.incomplete ? "recovery.read-error" : "recovery.empty"),
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .maxLines = 2,
               .flexGrow = 1.F}
          )
      );
    } else {
      root->addChild(
          ui::virtualListView(
              {.out = &m_list,
               .itemGap = 2.F,
               .adapter = this,
               .flexGrow = 1.F,
               .configure = [](VirtualListView& list) {
                 auto& scroll = list.scrollView();
                 scroll.setViewportPaddingH(12.F);
                 scroll.setViewportPaddingV(12.F);
                 scroll.setFill(colorSpecFromRole(ColorRole::SurfaceContainer));
                 scroll.setStyleRadius(Style::radiusLg);
               }}
          )
      );
      root->addChild(ui::label({.out = &m_status, .font = {.size = 13.F}, .maxLines = 2}));
      actions->addChild(
          ui::button(
              {.text = i18n::tr("recovery.copy"),
               .glyph = "copy",
               .controlHeight = 36.F,
               .variant = ButtonVariant::Outline,
               .onClick = [this] { copy(); }}
          )
      );
      actions->addChild(
          ui::button(
              {.text = i18n::tr("recovery.save"),
               .glyph = "file-export",
               .controlHeight = 36.F,
               .variant = ButtonVariant::Primary,
               .onClick = [this] { m_action = Action::Save; }}
          )
      );
      select(index);
    }
    root->addChild(std::move(actions));
    show(std::move(root), back->inputArea(), m_list ? 0 : viewerConfig(connection, true).width);
  }

  void Viewer::select(std::size_t index) {
    const auto count = m_reports.newestFirst.size();
    if (index >= count) {
      return;
    }
    m_index = index;
    if (m_count) {
      m_count->setText(i18n::tr("recovery.report-count", "current", index + 1, "count", count));
      m_previous->setEnabled(index > 0);
      m_next->setEnabled(index + 1 < count);
    }
    refresh();
    m_list->scrollView().requestScrollToOffset(0.F);

    if (auto crash = std::exchange(m_reports.newestFirst[index].crash, std::nullopt)) {
      m_backtraces.request(*crash, [this, index](std::string_view trace) {
        if (m_action != Action::Reading) {
          return;
        }
        m_reports.newestFirst[index].addBacktrace(trace);
        if (m_index == index) {
          refresh();
        }
      });
    }
  }

  void Viewer::refresh() {
    m_lines.clear();
    std::string_view text = m_reports.newestFirst[m_index].text;
    while (!text.empty()) {
      // Bound the size of one text texture even for a single very long log line.
      constexpr std::size_t chunk = 1024;
      const auto end = text.substr(0, chunk + 1).find('\n');
      if (end == text.npos && text.size() > chunk) {
        const auto boundary = StringUtils::truncateUtf8(text, chunk).size();
        m_lines.push_back(text.substr(0, boundary));
        text.remove_prefix(boundary);
        continue;
      }
      m_lines.push_back(text.substr(0, end));
      if (end == text.npos) {
        break;
      }
      text.remove_prefix(end + 1);
    }
    m_list->notifyDataChanged();
    // A late backtrace changes the displayed text after Copy.
    status((m_reports.incomplete ? i18n::tr("recovery.read-error") + " " : "") + i18n::tr("recovery.review"));
  }

  void Viewer::copy() {
    auto& clipboard = m_connection.extension<Clipboard>();
    const auto& text = m_reports.newestFirst[m_index].text;
    clipboard.setClipboardText(text);
    const bool copied = clipboard.clipboardText() == text;
    status(i18n::tr(copied ? "recovery.copied" : "recovery.copy-error"), !copied);
  }

  void Viewer::status(std::string_view text, bool error) {
    m_status->setText(text);
    m_status->setColor(colorSpecFromRole(error ? ColorRole::Error : ColorRole::OnSurfaceVariant));
    surface().requestLayout();
  }

  void Viewer::keyboard(const KeyboardEvent& event) {
    if (m_list && event.pressed && !event.preedit) {
      const auto key = event.sym;
      if (event.modifiers == KeyMod::Ctrl && !event.repeat) {
        if (key == XKB_KEY_c) {
          copy();
        }
        if (key == XKB_KEY_s) {
          m_action = Action::Save;
        }
      } else if (!event.modifiers) {
        auto& scroll = m_list->scrollView();
        const float offset = scroll.scrollOffset();
        const float page = scroll.height() * 0.9F;
        if (KeySymbol::isHome(key)) {
          scroll.setScrollOffset(0);
        } else if (KeySymbol::isEnd(key)) {
          scroll.setScrollOffset(scroll.maxScrollOffset());
        } else if (KeySymbol::isPageUp(key)) {
          scroll.setScrollOffset(offset - page);
        } else if (KeySymbol::isPageDown(key)) {
          scroll.setScrollOffset(offset + page);
        } else if (KeySymbol::isUp(key)) {
          scroll.setScrollOffset(offset - Style::scrollWheelStep);
        } else if (KeySymbol::isDown(key)) {
          scroll.setScrollOffset(offset + Style::scrollWheelStep);
        } else if (KeySymbol::isLeft(key)) {
          select(m_index - 1);
        } else if (KeySymbol::isRight(key)) {
          select(m_index + 1);
        }
      }
    }
    RecoveryPanel::keyboard(event);
  }

  float Viewer::measureItem(Renderer& renderer, std::size_t index, float width) {
    const auto line = m_lines[index];
    const auto metrics = renderer.measureText(line.empty() ? " " : line, kReportFont, width);
    return std::ceil(metrics.bottom - metrics.top);
  }

  std::unique_ptr<Node> Viewer::createItem() {
    return ui::label({.font = kReportFont, .color = colorSpecFromRole(ColorRole::OnSurface), .maxLines = 0});
  }

  void Viewer::bindItem(Renderer&, Node& item, std::size_t index, float width, ItemState) {
    auto& label = static_cast<Label&>(item);
    label.setMaxWidth(width);
    label.setText(m_lines[index]);
  }
} // namespace pollen::desktop::recovery
