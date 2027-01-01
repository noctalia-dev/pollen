// X11 window text reaches the compositor as bytes of unknown encoding; what leaves here is always UTF-8.
#include "xwayland/x11_text.h"

#include "check.h"

using umbriel::x11Text;

UMBRIEL_TEST(x11TextIsAlwaysUtf8) {
  CHECK(!x11Text(nullptr));
  CHECK(x11Text("") == "");
  CHECK(x11Text("xterm") == "xterm");
  CHECK(x11Text("ra\xC3\xADz \xE6\x97\xA5") == "ra\xC3\xADz \xE6\x97\xA5");
  // Latin-1, with the offending byte inside and at the start of a would-be sequence.
  CHECK(x11Text("MiniPC - ra\xEDz por UUID") == "MiniPC - ra\xC3\xADz por UUID");
  CHECK(x11Text("MiniPC \xB7 \xC1reas") == "MiniPC \xC2\xB7 \xC3\x81reas");
  CHECK(x11Text("caf\xE9") == "caf\xC3\xA9");
  CHECK(x11Text("\xFF") == "\xC3\xBF");
}

int main() { return RUN_TESTS(); }
