#include "app/application.h"
#include "app/shell_library.h"

#include <clocale>

int main(int argc, char* argv[]) {
  std::setlocale(LC_ALL, "");
  configureSharedLibrary();

  (void)argc;
  (void)argv;
  Application app;
  app.run();
  return 0;
}
