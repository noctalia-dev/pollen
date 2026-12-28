#include "features/environment/view.h"

#include "dialogs/dialogs.h"
#include "features/environment/variables.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/selectable_label.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <glib.h>

namespace pollen::environment {
  namespace {
    using namespace parts;
    struct Table {
      VariableMap base;
      VariableMap overrides;

      VariableMap rows() const {
        auto result = overrides;
        result.insert(base.begin(), base.end());
        return result;
      }

      VariableMap withoutOverride(const std::string& name) const {
        auto next = overrides;
        next.erase(name);
        return next;
      }
    };
    using Variables = std::shared_ptr<const Table>;

    std::unique_ptr<Button>
    action(const std::string& name, const char* glyph, const char* tip, std::function<void()> run) {
      auto control = button({}, glyph, std::move(run), ButtonVariant::Ghost, Style::controlHeightSm);
      control->inputArea()->setTabFocusKey("environment." + name + "." + glyph);
      control->setTooltip(i18n::tr(tip));
      return control;
    }

    std::string inheritedValue(const std::string& name) {
      const auto* value = g_getenv(name.c_str());
      if (!value) {
        return i18n::tr("settings.environment.unset");
      }
      if (!*value) {
        return i18n::tr("settings.environment.empty");
      }
      g_autofree char* display = g_utf8_make_valid(value, -1);
      return display;
    }

    std::unique_ptr<Flex> inheritedRow(const std::string& name) {
      auto line = row(Style::spaceXs);
      line->setPadding(Style::spaceXs, kOptionInset);
      auto copy = column(Style::spaceXs);
      copy->setFlexGrow(1);
      copy->addChild(text(name, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium, 0));
      auto detail = ui::selectableLabel(
          {.label = {
               .font = {.size = Style::fontSizeCaption},
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .maxLines = 0,
               .visible = false,
           }}
      );
      auto reveal = action(name, "eye", "settings.environment.show", {});
      reveal->setOnClick([name, label = detail.get(), toggle = reveal.get()] {
        const bool show = !label->visible();
        label->setText(show ? inheritedValue(name) : std::string{});
        label->setVisible(show);
        toggle->setGlyph(show ? "eye-off" : "eye");
        toggle->setTooltip(i18n::tr(show ? "settings.environment.hide" : "settings.environment.show"));
      });
      copy->addChild(std::move(detail));
      line->addChild(std::move(copy));
      line->addChild(std::move(reveal));
      return line;
    }

    void openInherited(Dialogs& dialogs) {
      // Only enumerate names. Keep inherited values out of the model, search index and saved overrides.
      auto names = std::make_shared<StringList>();
      g_auto(GStrv) keys = g_listenv();
      for (auto* key = keys; *key; ++key) {
        if (g_utf8_validate(*key, -1, nullptr)) {
          names->emplace_back(*key);
        }
      }
      std::ranges::sort(*names);
      dialogs.open([names] {
        return Dialog{
            .glyph = "terminal-2",
            .title = i18n::tr("settings.environment.inherited"),
            .content = OptionContent{
                .placeholder = i18n::tr("settings.environment.search"),
                .empty = i18n::tr("settings.environment.no-results"),
                .fill =
                    [names](Flex& list, std::string_view query, std::size_t limit) {
                      list.addChild(infoBox(i18n::tr("settings.environment.inherited-hint")));
                      std::size_t matches = 0;
                      query = StringUtils::trimView(query);
                      for (const auto& name : *names) {
                        if (!query.empty() && !StringUtils::containsInsensitive(name, query)) {
                          continue;
                        }
                        if (++matches > limit) {
                          continue;
                        }
                        list.addChild(inheritedRow(name));
                      }
                      return matches;
                    },
                .submit = [](std::string_view) {}, // Searching must never reveal a value.
                .batch = 32,
            },
        };
      });
    }

    Flex& addRow(Flex& block, std::string_view name, std::string_view value, bool header = false) {
      auto line = row(Style::spaceMd);
      const auto size = header ? Style::fontSizeCaption : Style::fontSizeBody;
      const auto role = header ? ColorRole::OnSurfaceVariant : ColorRole::OnSurface;
      auto key = text(name, size, role, FontWeight::Medium);
      key->setFlexGrow(2);
      key->setEllipsize(TextEllipsize::End);
      key->setTooltip(std::string(name));
      line->addChild(std::move(key));
      auto entry = text(
          value.empty() ? i18n::tr("settings.environment.empty") : value, size,
          value.empty() ? ColorRole::OnSurfaceVariant : role
      );
      entry->setFlexGrow(3);
      entry->setEllipsize(TextEllipsize::End);
      line->addChild(std::move(entry));
      auto actions = row(Style::spaceXs);
      actions->setMinWidth(2 * Style::controlHeightSm + Style::spaceXs);
      auto& result = *actions;
      line->addChild(std::move(actions));
      block.addChild(std::move(line));
      return result;
    }

    struct Draft {
      Variables variables;
      std::string original, name, value;

      const char* error() const {
        if (const auto* problem = nameError(name)) {
          return problem;
        }
        const bool duplicate =
            name != original && (variables->base.contains(name) || variables->overrides.contains(name));
        return duplicate ? "settings.environment.duplicate" : nullptr;
      }
    };

    void buildEditor(
        Flex& form, Flex& footer, const std::shared_ptr<Draft>& draft, const std::function<void()>& submit,
        Dialogs& dialogs, const Save& save
    ) {
      const bool adding = draft->original.empty();
      const bool fromConfig = draft->variables->base.contains(draft->original);
      auto apply = button(i18n::tr(adding ? "common.add" : "common.apply"), "check", submit, ButtonVariant::Primary);
      auto hint = text({}, Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
      const auto validate = [draft, control = apply.get(), label = hint.get()] {
        const auto* error = draft->error();
        control->setEnabled(!error);
        const bool warn = error && !draft->name.empty();
        label->setText(i18n::tr(warn ? error : "settings.environment.hint"));
        label->setColor(colorSpecFromRole(warn ? ColorRole::Error : ColorRole::OnSurfaceVariant));
      };
      validate();
      form.addChild(text(i18n::tr("settings.environment.name")));
      form.addChild(
          ui::input({
              .value = draft->name,
              .placeholder = "EDITOR",
              .enabled = !fromConfig,
              .onChange =
                  [draft, validate](const auto& value) {
                    draft->name = value;
                    validate();
                  },
              .configure = [](Input& input) { input.inputArea()->setTabFocusKey("environment.name"); },
          })
      );
      if (fromConfig) {
        form.addChild(text(
            i18n::tr("settings.environment.from-config"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant,
            FontWeight::Normal, 0
        ));
      }
      form.addChild(text(i18n::tr("settings.environment.value")));
      form.addChild(
          ui::input({
              .value = draft->value,
              .height = 84,
              .onChange = [draft](const auto& value) { draft->value = value; },
              .onSubmit = [submit](const auto&) { submit(); },
              .configure =
                  [](Input& input) {
                    input.setMultiline(true);
                    input.setSubmitOnEnter(true);
                    input.inputArea()->setTabFocusKey("environment.value");
                  },
          })
      );
      form.addChild(std::move(hint));
      if (draft->variables->overrides.contains(draft->original)) {
        auto clear = button(
            i18n::tr(fromConfig ? "settings.environment.reset" : "settings.environment.remove"),
            fromConfig ? "refresh" : "trash", [&dialogs, draft, save] {
              auto next = draft->variables->withoutOverride(draft->original);
              dialogs.close();
              save(std::move(next));
            }
        );
        clear->inputArea()->setTabFocusKey(fromConfig ? "environment.reset" : "environment.remove");
        footer.addChild(std::move(clear));
      }
      footer.addChild(ui::spacer());
      footer.addChild(button(i18n::tr("common.cancel"), {}, [&dialogs] { dialogs.close(); }, ButtonVariant::Outline));
      footer.addChild(std::move(apply));
    }

    void openEditor(Dialogs& dialogs, Draft initial, const Save& save) {
      auto draft = std::make_shared<Draft>(std::move(initial));
      const auto submit = [&dialogs, draft, save] {
        if (draft->error()) {
          return;
        }
        auto next = draft->variables->withoutOverride(draft->original);
        auto base = draft->variables->base.find(draft->name);
        if (base == draft->variables->base.end() || base->second != draft->value) {
          next[draft->name] = draft->value;
        }
        dialogs.close();
        save(std::move(next));
      };
      const auto fill = [&dialogs, draft, submit, save](ScrollView& body, Flex& footer) {
        buildEditor(*body.content(), footer, draft, submit, dialogs, save);
      };
      dialogs.open(
          [draft, submit, fill] {
            return Dialog{
                .glyph = "variable",
                .title = i18n::tr(draft->original.empty() ? "settings.environment.add" : "settings.environment.edit"),
                .content = DraftContent{.fill = fill},
                .submit = submit,
            };
          },
          draft->original.empty() ? "environment.name" : "environment.value"
      );
    }
  } // namespace

  void addControls(Flex& block, Dialogs& dialogs, const SettingsState::State& state, const Save& save) {
    const auto variables = std::make_shared<const Table>(
        state.inherited ? std::get<VariableMap>(*state.inherited) : VariableMap{},
        std::get<VariableMap>(state.displayed)
    );
    const auto rows = variables->rows();
    if (!rows.empty()) {
      addRow(block, i18n::tr("settings.environment.name"), i18n::tr("settings.environment.value"), true);
    }
    for (const auto& [name, value] : rows) {
      auto& actions = addRow(block, name, value);
      actions.addChild(action(name, "pencil", "settings.environment.edit", [&dialogs, variables, save, name, value] {
        openEditor(dialogs, {variables, name, name, value}, save);
      }));
      if (variables->overrides.contains(name)) {
        const auto remove = [variables, save, name] { save(variables->withoutOverride(name)); };
        actions.addChild(
            variables->base.contains(name) ? resetButton(name, "environment." + name + ".reset", remove)
                                           : action(name, "trash", "settings.environment.remove", remove)
        );
      }
    }
    auto buttons = ui::row({.align = FlexAlign::Center, .wrap = true, .gap = Style::spaceSm, .fillWidth = true});
    buttons->addChild(addButton(i18n::tr("settings.environment.add"), [&dialogs, variables, save] {
      openEditor(dialogs, {.variables = variables}, save);
    }));
    buttons->addChild(button(
        i18n::tr("settings.environment.view"), "search", [&dialogs] { openInherited(dialogs); }, ButtonVariant::Outline,
        Style::controlHeightSm
    ));
    block.addChild(std::move(buttons));
  }
} // namespace pollen::environment
