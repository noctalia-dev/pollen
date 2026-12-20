#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

// One outstanding desktop portal request per owner. Completion runs on the UI
// thread. Cancelling or destroying the owner also discards queued results.
class FileChooser {
public:
  struct Options {
    std::string title;
    std::filesystem::path startDirectory;
    bool directory = false;
    std::vector<std::string> extensions;
  };
  enum class Status { Selected, Cancelled, Failed };
  struct Result {
    Status status = Status::Failed;
    std::filesystem::path path;
  };

  ~FileChooser();
  void open(Options options, std::function<void(Result)> complete);
  void cancel();

private:
  std::shared_ptr<std::function<void(Result)>> m_complete;
  std::jthread m_worker;
};
