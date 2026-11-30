#pragma once

#define HAVE_ALSA 1

#define EXPORT
#define IMPORT

#define DELETE_COPY_AND_ASSIGNMENT_DEFAULTS(ClassName) \
    ClassName(const ClassName&) = delete; \
    ClassName(const ClassName&&) = delete; \
    ClassName& operator=(const ClassName&) = delete; \
    ClassName& operator=(const ClassName&&) = delete;

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <string>
#include <memory>
#include <cstdio>

namespace hcnau { namespace debug {
    static inline void info(const std::string& tag, const std::string& msg) {
        fprintf(stderr, "[%s] %s\n", tag.c_str(), msg.c_str());
    }
    static inline void error(const std::string& tag, const std::string& msg) {
        fprintf(stderr, "[%s] ERROR: %s\n", tag.c_str(), msg.c_str());
    }
} }