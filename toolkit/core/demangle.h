#pragma once

#include <cstdlib>
#include <cxxabi.h>
#include <memory>
#include <string>

namespace pollen {
  inline std::string demangle(const char* name) {
    int status = 0;
    std::unique_ptr<char, decltype(&std::free)> demangled{
        abi::__cxa_demangle(name, nullptr, nullptr, &status), &std::free
    };
    if (status == 0 && demangled != nullptr) {
      return demangled.get();
    }
    return name != nullptr ? std::string(name) : std::string("<unknown>");
  }
} // namespace pollen
