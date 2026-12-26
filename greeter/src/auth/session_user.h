#pragma once

// MIT License
//
// Copyright (c) 2026 Noctalia Authors
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#include <cerrno>
#include <pwd.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace greeter {
  enum class UserField { Name, Home };

  // PAM may canonicalize the name, but it must still identify this session's owner.
  inline std::string sessionUser(const char* alias = nullptr, UserField field = UserField::Name) {
    const uid_t uid = ::getuid();
    if (uid != ::geteuid()) {
      return {};
    }
    passwd entry{};
    passwd* result = nullptr;
    std::vector<char> buffer(4096);
    for (;;) {
      const int rc = alias ? ::getpwnam_r(alias, &entry, buffer.data(), buffer.size(), &result)
                           : ::getpwuid_r(uid, &entry, buffer.data(), buffer.size(), &result);
      if (rc == 0 && result && result->pw_uid == uid && result->pw_name) {
        if (field == UserField::Home) {
          return result->pw_dir ? result->pw_dir : "";
        }
        return result->pw_name;
      }
      if (rc != ERANGE || buffer.size() >= (1U << 20)) {
        return {};
      }
      buffer.resize(buffer.size() * 2);
    }
  }
} // namespace greeter
