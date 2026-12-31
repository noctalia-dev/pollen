#include "shell/desktop/icons/desktop_group_panel.h"

#include "config/config_service.h"
#include "cursor-shape-v1-client-protocol.h"
#include "render/render_context.h"
#include "render/render_target.h"
#include "shell/desktop/desktop_output.h"
#include "shell/wayland/layer_surface.h"
#include "ui/builders.h"
#include "ui/style.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>

namespace {
  constexpr float padding = Style::spaceMd;
  constexpr float header = 44;
  constexpr float iconSize = 44;

  // Preview and commit use the same insertion order. Hit testing stays on the fixed grid.
  int reorderedIndex(int index, int from, int to) {
    if (index == from) {
      return to;
    }
    if (index > from && index <= to) {
      return index - 1;
    }
    if (index < from && index >= to) {
      return index + 1;
    }
    return index;
  }
} // namespace

DesktopGroupPanel::DesktopGroupPanel(DesktopIcons& owner) : m_owner(owner) {
  m_input.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
    m_owner.m_wayland.setCursorShape(serial, shape);
  });
}
DesktopGroupPanel::~DesktopGroupPanel() { close(); }

bool DesktopGroupPanel::locked() const { return m_owner.m_config.config().desktopIcons.locked; }

void DesktopGroupPanel::open(DesktopIconSelection selection, Mode mode) {
  close();
  if (!selection.group
      || selection.group->members.size() < 2
      || !m_owner.m_layout
      || !m_owner.m_grids.contains(selection.output)) {
    return;
  }
  const auto* current = m_owner.m_layout->group(selection.group->members.front());
  if (!current || *current != *selection.group) {
    return;
  }

  const auto& files = m_owner.m_folder.files();
  for (const auto& member : current->members) {
    auto it = std::ranges::find(files, member, &DesktopFile::path);
    if (it == files.end()) {
      m_files.clear();
      return;
    }
    m_files.push_back(*it);
  }
  m_selection = std::move(selection);
  m_mode = locked() ? Mode::Browse : mode;
  m_surface = std::make_unique<LayerSurface>(
      m_owner.m_wayland,
      LayerSurfaceConfig{
          .nameSpace = "pollen-desktop-group",
          .layer = LayerShellLayer::Overlay,
          .anchor = LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right,
          .exclusiveZone = -1,
          .keyboard = LayerShellKeyboard::Exclusive,
      }
  );
  m_surface->setRenderContext(&m_owner.m_renderer);
  m_surface->setAnimationManager(&m_animations);
  m_surface->setConfigureCallback([this](std::uint32_t, std::uint32_t) { m_surface->requestLayout(); });
  m_surface->setPrepareFrameCallback([this](bool, bool needsLayout) {
    if (needsLayout && (m_mode == Mode::Browse || !m_field)) {
      layout();
    } else {
      // Text changes also invalidate layout. Keep the editor and its selection alive.
      if (needsLayout && m_scene) {
        m_scene->layout(m_surface->renderTarget().renderer());
      }
      for (const auto& tile : m_tiles) {
        tile.updatePreview(m_surface->renderTarget().renderer());
      }
    }
  });
  if (!m_surface->initialize(m_selection.output)) {
    close();
  }
}

void DesktopGroupPanel::close() {
  if (!m_surface) {
    return;
  }
  if (onClosing) {
    onClosing();
  }
  m_input.setTextInputContext(nullptr, nullptr);
  m_input.setSceneRoot(nullptr);
  m_field = nullptr;
  m_title = nullptr;
  m_mode = Mode::Browse;
  m_surface->setSceneRoot(nullptr);
  m_surface.reset();
  m_scene.reset();
  m_tiles.clear();
  m_slides.clear();
  m_owner.m_previews.releaseUnusedFrames();
  m_files.clear();
  m_selection = {};
  m_card = m_edit = nullptr;
  m_press.reset();
  m_hover = m_focus = -1;
  m_row = 0;
  m_scroll = 0;
}

void DesktopGroupPanel::requestRedraw() {
  if (m_surface) {
    m_surface->requestRedraw();
  }
}

void DesktopGroupPanel::layout() {
  auto& context = m_owner.m_renderer;
  context.makeCurrent(m_surface->renderTarget());
  auto& renderer = m_surface->renderTarget().renderer();
  const auto width = static_cast<float>(m_surface->width());
  const auto height = static_cast<float>(m_surface->height());
  const auto& anchor = m_selection.iconBounds;
  m_cellWidth = std::max(120.0F, std::ceil(104 * context.textScale()));
  m_cellHeight = iconSize + 2 * Style::spaceSm + std::ceil(3 * Style::fontSizeCaption * context.textScale());
  const int preferred = count() <= 3 ? count() : std::min(4, static_cast<int>(std::ceil(std::sqrt(count()))));
  m_columns = std::clamp(static_cast<int>((width - 4 * padding) / m_cellWidth), 1, preferred);
  const int total = (count() + m_columns - 1) / m_columns;
  m_rows = std::clamp(static_cast<int>((height - 3 * header - padding) / m_cellHeight), 1, std::min(total, 5));
  m_row = std::clamp(m_row, 0, total - m_rows);
  const float w = 2 * padding + static_cast<float>(m_columns) * m_cellWidth;
  const float h = header + static_cast<float>(m_rows) * m_cellHeight + padding;
  const float right = static_cast<float>(anchor.x + anchor.width) + Style::spaceSm;
  const float left = static_cast<float>(anchor.x) - Style::spaceSm - w;
  const float x = std::clamp(
      (right + w + padding <= width && (!Style::rtl() || left < padding)) ? right : left, padding,
      std::max(padding, width - w - padding)
  );
  const float y = std::clamp(
      static_cast<float>(anchor.y + anchor.height / 2) - h / 2, header, std::max(header, height - h - header)
  );

  auto scene = ui::node({.width = width, .height = height});
  auto card = ui::box(
      {.out = &m_card,
       .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
       .border = colorSpecFromRole(ColorRole::OutlineVariant),
       .styleRadius = Style::radiusXl,
       .width = w,
       .height = h}
  );
  card->setPosition(x, y);
  const TextFont titleFont{.size = Style::fontSizeTitle, .weight = FontWeight::SemiBold};
  auto title = ui::label(
      {.out = &m_title,
       .text = m_selection.group->name,
       .font = titleFont,
       .maxWidth = w - header - padding * 2,
       .maxLines = 1,
       .ellipsize = TextEllipsize::End}
  );
  title->layout(renderer);
  title->setPosition(
      Style::rtl() ? w - Style::spaceLg - title->width() : Style::spaceLg, (header - title->height()) / 2
  );
  card->addChild(std::move(title));
  m_edit = nullptr;
  if (!locked()) {
    auto field = ui::input(
        {.out = &m_field,
         .font = titleFont,
         .controlHeight = 32,
         .horizontalPadding = Style::spaceSm,
         .clearButtonEnabled = false,
         .width = w - 2 * Style::spaceSm,
         .visible = false,
         .onSubmit = [this](const std::string&) { finishName(true); },
         .submitOnFocusLoss = false}
    );
    field->setPosition(Style::spaceSm, (header - 32) / 2);
    card->addChild(std::move(field));
    auto button = ui::box({.out = &m_edit, .styleRadius = Style::radiusMd, .width = 32, .height = 32});
    auto pencil = ui::glyph(
        {.glyph = "pencil", .glyphSize = Style::fontSizeTitle, .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
    );
    pencil->layout(renderer);
    pencil->setPosition((32 - pencil->width()) / 2, (32 - pencil->height()) / 2);
    applyItemState(*button, {});
    button->addChild(std::move(pencil));
    button->setPosition(Style::rtl() ? padding : w - padding - 32, (header - 32) / 2);
    card->addChild(std::move(button));
  }
  if (total > m_rows) {
    const float step = (h - header - padding) / static_cast<float>(total);
    auto thumb = ui::box(
        {.fill = colorSpecFromRole(ColorRole::OnSurfaceVariant, 0.6F),
         .styleRadius = Style::radiusSm,
         .width = 3,
         .height = step * static_cast<float>(m_rows)}
    );
    thumb->setPosition(Style::rtl() ? 4 : w - 7, header + step * static_cast<float>(m_row));
    card->addChild(std::move(thumb));
  }
  scene->addChild(std::move(card));
  m_tiles.clear();
  const int pixels = static_cast<int>(std::ceil(iconSize * m_surface->effectiveBufferScale()));
  const auto addTile = [&](int i) {
    const auto& file = m_files[static_cast<std::size_t>(i)];
    m_tiles.push_back(
        desktop_icon::fileTile(
            *scene, {i % m_columns, i / m_columns}, file, desktop_icon::resolveIcon(m_icons, file, pixels), iconSize,
            m_cellWidth - Style::spaceXs, m_cellHeight - Style::spaceXs,
            m_owner.m_config.config().desktopIcons.insertHint, renderer, m_owner.m_previews.acquire(file), true
        )
    );
  };
  const int first = m_row * m_columns;
  const int end = std::min(count(), first + m_rows * m_columns);
  for (int i = first; i < end; ++i) {
    addTile(i);
  }
  // Keep the grabbed tile under the pointer when the wheel scrolls its original row out of view.
  if (m_press && m_press->dragging && (m_press->index < first || m_press->index >= end)) {
    addTile(m_press->index);
  }
  m_owner.m_previews.releaseUnusedFrames();
  m_slides.assign(m_tiles.size(), Slide{});
  scene->setAnimationManager(&m_animations);
  scene->layout(renderer);
  const bool opening = !m_scene;
  m_surface->setSceneRoot(scene.get());
  m_scene = std::move(scene);
  if (m_mode == Mode::Rename) {
    editName();
    m_scene->layout(renderer);
  }
  if (opening) {
    m_animations.animate(
        0.0F, 1.0F, Style::animFast, Easing::EaseOutCubic,
        [root = m_scene.get()](float value) { root->setOpacity(value); }, {}, m_scene.get()
    );
  }
  paint(false);
}

int DesktopGroupPanel::hit(float x, float y) const {
  if (!m_card->containsScenePoint(x, y)) {
    return -1;
  }
  const float cx = x - m_card->x() - padding;
  const float cy = y - m_card->y() - header;
  if (cx < 0 || cy < 0) {
    return -1;
  }
  const int column = static_cast<int>(cx / m_cellWidth);
  const int row = static_cast<int>(cy / m_cellHeight);
  if (column >= m_columns || row >= m_rows) {
    return -1;
  }
  const int index = (m_row + row) * m_columns + (Style::rtl() ? m_columns - column - 1 : column);
  return index < count() ? index : -1;
}

Vec2 DesktopGroupPanel::slotOrigin(int slot) const {
  const int column = Style::rtl() ? m_columns - 1 - slot % m_columns : slot % m_columns;
  const int row = slot / m_columns - m_row;
  return {
      m_card->x() + padding + static_cast<float>(column) * m_cellWidth + Style::spaceXs / 2,
      m_card->y() + header + static_cast<float>(row) * m_cellHeight + Style::spaceXs / 2
  };
}

void DesktopGroupPanel::slideTo(std::size_t index, Vec2 position) {
  auto& box = *m_tiles[index].box;
  if (box.x() == position.x && box.y() == position.y) {
    return;
  }

  // Retarget from the current frame if the pointer reverses before a slide finishes.
  m_animations.cancelForOwner(&box);
  auto& state = m_slides[index];
  state.x.value = box.x() + box.translateX();
  state.y.value = box.y() + box.translateY();
  const float dx = static_cast<float>(state.x.value) - position.x;
  const float dy = static_cast<float>(state.y.value) - position.y;
  box.setPosition(position.x, position.y);
  box.setTranslate(dx, dy);

  // Wrap at the row edges instead of crossing over unrelated icons.
  const bool wrap = std::abs(dy) >= m_cellHeight * 0.75F && std::abs(dx) >= m_cellWidth * 0.75F;
  if (wrap) {
    state = {};
    const auto slide = [&box, dx, dy, opacity = box.opacity()](float t) {
      const float edge = std::copysign(Style::spaceLg, dx);
      const bool leaving = t < 0.5F;
      box.setTranslate(leaving ? dx + edge * t * 2 : -edge * (1 - t) * 2, leaving ? dy : 0);
      box.setOpacity(leaving ? opacity * (1 - 2 * t) : 2 * t - 1);
    };
    m_animations.animateSpring({}, 1, kLayoutSpring, slide, {}, &box);
    return;
  }

  m_animations.animateSprings(
      {kLayoutSpring.stiffness, 0.05},
      [this, index, opacity = SpringState{box.opacity()}](const SpringStep& step) mutable {
        auto& target = *m_tiles[index].box;
        auto& [x, y] = m_slides[index];
        const bool settledX = step.advance(x, target.x());
        const bool settledY = step.advance(y, target.y());
        target.setTranslate(static_cast<float>(x.value - target.x()), static_cast<float>(y.value - target.y()));
        if (opacity.value != 1) {
          const auto fade = step.snapping() ? SpringStep::snap() : SpringStep(kLayoutSpring, step.seconds());
          const bool opaque = fade.advance(opacity, 1);
          target.setOpacity(static_cast<float>(opacity.value));
          return settledX && settledY && opaque;
        }
        return settledX && settledY;
      },
      {}, &box
  );
}

void DesktopGroupPanel::paint(bool animate) {
  const bool dragging = m_press && m_press->dragging && !locked();
  for (std::size_t i = 0; i < m_tiles.size(); ++i) {
    const auto& tile = m_tiles[i];
    const int index = tile.cell.row * m_columns + tile.cell.column;
    const bool held = m_press && m_press->index == index;
    const bool moving = held && dragging;
    tile.paint(
        {.chosen = moving,
         .target = index == m_focus,
         .hovered = !dragging && index == m_hover,
         .pressed = held && !dragging}
    );
    const int slot = dragging && m_hover >= 0 ? reorderedIndex(index, m_press->index, m_hover) : index;
    auto position = slotOrigin(slot);
    if (tile.target) {
      tile.target->setOpacity(moving && m_hover >= 0 ? 1.0F : 0.0F);
      tile.target->setPosition(position.x, position.y);
    }
    tile.box->setZIndex(moving ? 1 : 0);
    const int row = slot / m_columns - m_row;
    const bool visible = moving || (row >= 0 && row < m_rows);
    if (moving) {
      // Scrolling can move the source cell off screen. Keep the grab point under the pointer.
      position = {m_press->origin.x + m_press->dx, m_press->origin.y + m_press->dy};
    } else if (animate && visible) {
      slideTo(i, position);
      continue;
    }
    m_animations.cancelForOwner(tile.box);
    m_slides[i] = {};
    tile.box->setPosition(position.x, position.y);
    tile.box->setTranslate(0, 0);
    tile.box->setOpacity(visible ? 1.0F : 0.0F);
  }
  requestRedraw();
}

void DesktopGroupPanel::openMember(int index) {
  auto* output = m_selection.output;
  auto file = m_files[static_cast<std::size_t>(index)];
  close();
  m_owner.open(output, {std::move(file)});
}

void DesktopGroupPanel::memberMenu(int index, PopupAnchorRect anchor, std::uint32_t serial) {
  auto selection = DesktopIconSelection{
      .output = m_selection.output,
      .menuAnchor = anchor,
      .anchor = m_selection.anchor,
      .files = {m_files[static_cast<std::size_t>(index)]}
  };
  if (onMenu) {
    onMenu(std::move(selection), serial);
  }
}

void DesktopGroupPanel::editName() {
  if (locked() || !m_field) {
    return;
  }
  m_mode = Mode::Rename;
  m_focus = m_hover = -1;
  m_title->setVisible(false);
  m_edit->setVisible(false);
  m_field->setValue(m_selection.group->name);
  m_field->setVisible(true);
  m_input.setSceneRoot(m_scene.get());
  m_input.setTextInputContext(m_surface->wlSurface(), m_owner.m_wayland.textInputService());
  m_input.setFocus(m_field->inputArea());
  m_field->selectAll();
  paint();
  m_surface->requestLayout();
}

void DesktopGroupPanel::finishName(bool save) {
  m_mode = Mode::Browse;
  m_input.setTextInputContext(nullptr, nullptr);
  m_input.setSceneRoot(nullptr);
  auto& group = *m_selection.group;
  const auto name = StringUtils::trim(m_field->value());
  if (save && !locked() && !name.empty() && name != group.name && m_owner.m_layout->renameGroup(group, name)) {
    group.name = name;
    m_owner.requestLayout();
  }
  m_field->setVisible(false);
  m_title->setText(group.name);
  m_title->setVisible(true);
  m_edit->setVisible(true);
  m_surface->requestLayout();
}

bool DesktopGroupPanel::handleEditPointer(const PointerEvent& event, float x, float y) {
  if (event.type == PointerEvent::Type::Button && event.pressed && !m_field->containsScenePoint(x, y)) {
    finishName(true);
    return false;
  }
  switch (event.type) {
  case PointerEvent::Type::Enter:
    m_input.pointerEnter(x, y, event.serial);
    break;
  case PointerEvent::Type::Leave:
    m_input.pointerLeave();
    break;
  case PointerEvent::Type::Motion:
    m_input.pointerMotion(x, y, event.serial);
    break;
  case PointerEvent::Type::Button:
    m_input.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
    break;
  case PointerEvent::Type::Axis:
    break;
  }
  return true;
}

void DesktopGroupPanel::drop(int index, float x, float y) {
  auto& group = *m_selection.group;
  if (m_card->containsScenePoint(x, y)) {
    if (m_hover >= 0
        && m_owner.m_layout->reorder(group, static_cast<std::size_t>(index), static_cast<std::size_t>(m_hover))) {
      auto file = std::move(m_files[static_cast<std::size_t>(index)]);
      m_files.erase(m_files.begin() + index);
      m_files.insert(m_files.begin() + m_hover, std::move(file));
      // Keep the live nodes so the preview finishes in place after release.
      for (auto& tile : m_tiles) {
        const int next = reorderedIndex(tile.cell.row * m_columns + tile.cell.column, index, m_hover);
        tile.cell = {next % m_columns, next / m_columns};
      }
      m_owner.requestLayout();
    }
    return;
  }

  const auto& outputs = m_owner.m_wayland.outputs();
  const auto* from = outputs.find(m_selection.output);
  if (!from) {
    return;
  }
  const double gx = static_cast<double>(from->logicalX) + x;
  const double gy = static_cast<double>(from->logicalY) + y;
  const auto* to = desktop_output::outputAtGlobalPoint(outputs, gx, gy);
  if (!to || !m_owner.m_grids.contains(to->output)) {
    return;
  }
  m_owner.detach(
      m_selection, static_cast<std::size_t>(index),
      {to->output, static_cast<float>(gx - to->logicalX), static_cast<float>(gy - to->logicalY)}
  );
  close();
}

bool DesktopGroupPanel::onPointerEvent(const PointerEvent& event) {
  if (!m_surface) {
    return false;
  }
  auto* surface = event.surface ? event.surface : m_owner.m_wayland.lastPointerSurface();
  if (surface != m_surface->wlSurface()) {
    if (event.type == PointerEvent::Type::Button && event.pressed) {
      if (m_mode == Mode::Rename && m_field) {
        finishName(true);
      }
      close();
    }
    return false;
  }
  if (event.type == PointerEvent::Type::Enter) {
    m_owner.m_wayland.setCursorShape(event.serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
  }
  if (!m_card) {
    return true;
  }
  const auto x = static_cast<float>(event.sx);
  const auto y = static_cast<float>(event.sy);
  if (m_mode == Mode::Rename && handleEditPointer(event, x, y)) {
    return true;
  }
  m_hover = event.type == PointerEvent::Type::Leave ? -1 : hit(x, y);
  const bool edit = m_edit && m_edit->containsScenePoint(x, y);
  if (m_edit) {
    applyItemState(*m_edit, {.hovered = edit});
  }
  if (event.type == PointerEvent::Type::Button) {
    if (event.pressed && !m_card->containsScenePoint(x, y)) {
      close();
      return true;
    }
    if (event.pressed && event.button == BTN_RIGHT && m_hover >= 0 && !m_press) {
      memberMenu(m_hover, {static_cast<int>(x), static_cast<int>(y)}, event.serial);
      return true;
    }
    if (event.button != BTN_LEFT) {
      return true;
    }
    if (event.pressed) {
      if (edit || (m_edit && m_title->containsScenePoint(x, y))) {
        editName();
        return true;
      }
      if (m_hover >= 0) {
        m_press = Press{m_hover, x, y, slotOrigin(m_hover)};
      }
    } else if (m_press) {
      const auto held = *m_press;
      m_press.reset();
      if (held.dragging) {
        if (!locked()) {
          drop(held.index, x, y);
        }
        if (!m_surface) {
          return true;
        }
      } else if (held.index == m_hover) {
        openMember(held.index);
        return true;
      }
    }
  } else if (event.type == PointerEvent::Type::Axis && (!m_press || (m_press->dragging && !locked()))) {
    m_scroll += event.axisLines != 0 ? event.axisLines : static_cast<float>(event.axisValue) / 40;
    const auto steps = static_cast<int>(m_scroll);
    m_scroll -= static_cast<float>(steps);
    const auto next = std::clamp(m_row + steps, 0, (count() - 1) / m_columns + 1 - m_rows);
    if (next != m_row) {
      m_row = next;
      m_hover = m_press ? hit(m_press->x + m_press->dx, m_press->y + m_press->dy) : -1;
      m_focus = -1;
      m_surface->requestLayout();
      return true;
    }
  } else if (event.type == PointerEvent::Type::Motion) {
    m_focus = -1;
    if (m_press) {
      m_press->dx = x - m_press->x;
      m_press->dy = y - m_press->y;
      if (std::max(std::abs(m_press->dx), std::abs(m_press->dy)) >= Style::dragStartThreshold) {
        m_press->dragging = true;
      }
    }
  }
  paint();
  return true;
}

bool DesktopGroupPanel::onKeyboardEvent(const KeyboardEvent& event) {
  if (!m_surface) {
    return false;
  }
  const auto matches = [&](KeybindAction action) {
    return m_owner.m_config.matchesKeybind(action, event.sym, event.modifiers);
  };
  if (m_mode == Mode::Rename) {
    if (!m_field) {
      return true;
    }
    if (event.pressed && !event.preedit && matches(KeybindAction::Cancel)) {
      finishName(false);
    } else {
      m_input.keyEvent(event.sym, event.utf32, event.modifiers, event.pressed, event.preedit);
    }
    return true;
  }
  if (!event.pressed || event.preedit) {
    return true;
  }
  if (matches(KeybindAction::Cancel)) {
    close();
    return true;
  }
  if (m_press || !m_card) {
    return true;
  }
  if (matches(KeybindAction::Rename)) {
    editName();
    return true;
  }
  if (m_focus >= 0 && matches(KeybindAction::Validate)) {
    openMember(m_focus);
    return true;
  }
  if (m_focus >= 0 && matches(KeybindAction::ContextMenu)) {
    const DesktopIconCell cell{m_focus % m_columns, m_focus / m_columns};
    const auto tile = std::ranges::find(m_tiles, cell, &desktop_icon::Tile::cell);
    if (tile == m_tiles.end()) {
      return true;
    }
    memberMenu(
        m_focus, {static_cast<int>(tile->box->x()), static_cast<int>(tile->box->y())},
        m_owner.m_wayland.lastInputSerial()
    );
    return true;
  }
  int step = 0;
  if (matches(KeybindAction::Left)) {
    step = Style::rtl() ? 1 : -1;
  } else if (matches(KeybindAction::Right)) {
    step = Style::rtl() ? -1 : 1;
  } else if (matches(KeybindAction::Up)) {
    step = -m_columns;
  } else if (matches(KeybindAction::Down)) {
    step = m_columns;
  } else if (matches(KeybindAction::TabNext)) {
    step = 1;
  } else if (matches(KeybindAction::TabPrevious)) {
    step = -1;
  } else {
    return true;
  }
  m_hover = -1;
  m_focus = m_focus < 0 ? 0 : std::clamp(m_focus + step, 0, count() - 1);
  const int next = std::clamp(m_row, m_focus / m_columns - m_rows + 1, m_focus / m_columns);
  if (next != m_row) {
    m_row = next;
    m_surface->requestLayout();
  } else {
    paint();
  }
  return true;
}
