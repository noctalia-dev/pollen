#include "secret.h"

#include "tests/test_check.h"

#include <string>

int main() {
  pollen::pinentry::Secret secret;
  EditBuffer buffer;
  buffer.setPasswordStorage(secret);
  buffer.insert("aé🐈z", EditKind::Typing);
  TEST_CHECK(buffer.text() == "****" && buffer.caret() == 4);
  TEST_CHECK(secret.value() == "aé🐈z");
  TEST_CHECK(!buffer.undo() && buffer.surrounding().text.empty());

  // A backwards selection spans two masks but six bytes in the passphrase.
  buffer.select(3, 1);
  TEST_CHECK(buffer.selectedText() == "**");
  buffer.setPreedit("x", -1, -1);
  TEST_CHECK(!buffer.composing() && secret.value() == "aé🐈z");
  buffer.insert("β", EditKind::Typing);
  TEST_CHECK(secret.value() == "aβz" && buffer.caret() == 2);
  const std::string longText(4096, 'q');
  buffer.insert(longText, EditKind::Typing);
  TEST_CHECK(secret.value() == "aβ" + longText + "z");
  TEST_CHECK(buffer.erase(1, buffer.caret()));
  TEST_CHECK(secret.value() == "az" && buffer.text() == "**");
  buffer.setText({});
  TEST_CHECK(secret.value().empty() && buffer.text().empty());
  buffer.insert("second", EditKind::Typing);
  buffer.setSecret(false);
  TEST_CHECK(secret.value().empty() && buffer.text().empty());
  buffer.setText("ordinary");
  TEST_CHECK(secret.value().empty() && buffer.text() == "ordinary");
}
