#include "shell/clipboard/clipboard_entry_text.h"

#include "i18n/i18n.h"
#include "shell/clipboard/clipboard_history.h"
#include "util/string_utils.h"

namespace clipboard_entry_text {

  namespace {

    std::string collapseWhitespace(std::string_view text) {
      std::string out;
      out.reserve(text.size());

      bool lastWasSpace = true;
      for (char ch : text) {
        const bool isWhitespace = (ch == ' ' || ch == '\n' || ch == '\t' || ch == '\r');
        if (isWhitespace) {
          if (!lastWasSpace) {
            out.push_back(' ');
          }
          lastWasSpace = true;
          continue;
        }
        out.push_back(ch);
        lastWasSpace = false;
      }

      if (!out.empty() && out.back() == ' ') {
        out.pop_back();
      }
      return out;
    }

  } // namespace

  std::string title(const ClipboardEntry& entry) {
    if (!entry.textPreview.empty()) {
      return collapseWhitespace(entry.textPreview);
    }
    if (entry.isImage()) {
      return i18n::tr("clipboard.entry.image");
    }
    return entry.dataMimeType.empty() ? i18n::tr("clipboard.entry.title") : entry.dataMimeType;
  }

  bool isLink(std::string_view text) {
    text = StringUtils::trimView(text);
    return (text.starts_with("https://") || text.starts_with("http://"))
        && text.find_first_of(" \t\n\r") == std::string_view::npos;
  }

} // namespace clipboard_entry_text
