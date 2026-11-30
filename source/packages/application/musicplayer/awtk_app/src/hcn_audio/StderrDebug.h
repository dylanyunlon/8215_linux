#pragma once

#include "sdk/IDebug.h"
#include <cstdio>

class StderrDebug : public hcnau::core::sdk::IDebug {
public:
    void Verbose(const char* tag, const char* msg) override {
    }
    void Info(const char* tag, const char* msg) override {
        fprintf(stderr, "[%s] %s\n", tag, msg);
    }
    void Warning(const char* tag, const char* msg) override {
        fprintf(stderr, "[%s] WARN: %s\n", tag, msg);
    }
    void Error(const char* tag, const char* msg) override {
        fprintf(stderr, "[%s] ERROR: %s\n", tag, msg);
    }
};
