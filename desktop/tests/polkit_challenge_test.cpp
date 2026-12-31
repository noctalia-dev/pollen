#include "polkit/challenge.h"
#include "test_check.h"

int main() {
  pollen::desktop::polkit::Challenge form;
  form.showNotice("Scan your finger", false);
  TEST_CHECK(!form.question && !form.error);
  form.showNotice("Scan failed", true);
  TEST_CHECK(form.error && form.notice == "Scan failed");
  form.showNotice("Scan again", false);
  TEST_CHECK(!form.error && form.notice == "Scan again");

  // Falling back to a password replaces the previous device instruction.
  form.ask("Password", false);
  TEST_CHECK(form.question && !form.question->echo && form.notice.empty());
  form.answered();
  TEST_CHECK(!form.question && !form.error && form.notice.empty());

  // A retry keeps the actual failure until the next answer.
  form.showNotice("Incorrect password", true);
  form.reject("Authentication failed");
  form.ask("Password", false);
  TEST_CHECK(form.error && form.notice == "Incorrect password");
  form.answered();
  TEST_CHECK(!form.question && !form.error && form.notice.empty());

  // A status update alone must not change an outstanding prompt.
  form.ask("Account", true);
  form.showNotice("Choose an account", false);
  TEST_CHECK(form.question && form.question->echo && form.question->text == "Account");
  form.answered();
  form.ask("PIN", false);
  TEST_CHECK(form.question && !form.question->echo);
  form.answered();
  form.showNotice("Touch your security key", false);
  form.showNotice("", true);
  form.reject("Authentication failed");
  TEST_CHECK(!form.question && form.error && form.notice == "Authentication failed");
}
