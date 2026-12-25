#pragma once

#include "app/notice.h"
#include "dialogs/dialogs.h"
#include "dialogs/picker_dialog.h"
#include "render/scene/node.h"

#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>

class Button;
class FileChooser;
class Flex;
class Input;
class Label;

namespace pollen {
  struct CalendarHost {
    Dialogs& dialogs;
    PickerDialog& pickerDialog;
    FileChooser& fileChooser;
    std::function<bool()> canEditDesktop;
    std::function<std::string()> activationToken;
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void()> requestBody;
    std::function<void()> refreshDesktop;
    std::function<void()> enableSync;
  };

  class CalendarAccounts {
  public:
    explicit CalendarAccounts(CalendarHost host);
    void refresh();
    void addList(Flex& content);
    bool pending() const { return m_pending.has_value(); }

  private:
    using Json = nlohmann::json;
    enum class Selection { Unchanged, Defaults, Custom };
    struct Draft {
      // Out of line: Clang rejects optional<Draft>::emplace() when the implicit constructor needs these initializers.
      Draft();
      std::string revision, id;
      Json account;
      Json fields = Json::object();
      std::size_t provider = 0;
      bool manualId = false;
      Selection selection = Selection::Unchanged;
      bool confirming = false;
      std::string blocked;
      bool create() const { return account.is_null(); }
      const std::string& value(const char* key) const;
      void change(const char* key, const std::string& value);
    };
    struct Pending {
      std::string token, id;
    };
    void showEditor(std::string focus);
    void preservePasswordField();
    void buildEditor(Flex& content);
    void buildFooter(Flex& footer);
    void setColor(const std::string& value);
    void discard();
    bool canWrite() const;
    bool connecting() const;
    void updateActions();
    void sync();
    void open(std::string_view id = {});
    void chooseProvider(std::size_t index);
    void chooseFolder();
    void addSources(Flex& content);
    void submit(bool connect);
    void finish(std::string_view result);
    void clearPassword();

    CalendarHost m_host;
    Json m_snapshot;
    bool m_unavailable = true;
    bool m_listDirty = false;
    std::optional<Draft> m_draft;
    std::optional<Pending> m_pending;
    Button* m_save = nullptr;
    Button* m_connect = nullptr;
    Button* m_remove = nullptr;
    Label* m_googleHint = nullptr;
    Input* m_password = nullptr;
    std::unique_ptr<Node> m_detachedPassword;
  };
} // namespace pollen
