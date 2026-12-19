#include "app/application.h"
#include "core/application_identity.h"

#include <clocale>
#include <print>

int main(int argc, char* argv[]) {
  std::setlocale(LC_ALL, "");
  setApplicationIdentity({.name = "pollen-desktop", .envPrefix = "POLLEN_DESKTOP"});

  (void)argc;
  (void)argv;
  Application app;
  app.run();
  return 0;
}
