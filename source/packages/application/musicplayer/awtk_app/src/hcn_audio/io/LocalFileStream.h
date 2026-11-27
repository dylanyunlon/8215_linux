/*
 * LocalFileStream.h — Simplified IDataStream for local file access.
 * Derived from musikcube's LocalFileStream (BSD-3-Clause).
 */
#pragma once

#include "../sdk/IDataStream.h"
#include <cstdio>
#include <string>

class LocalFileStream : public hcnau::core::sdk::IDataStream {
public:
    LocalFileStream();
    ~LocalFileStream() override;

    bool Open(const char* uri, hcnau::core::sdk::OpenFlags flags) override;
    bool Close() override;
    void Interrupt() override { Close(); }
    void Release() override { delete this; }
    bool Readable() override { return true; }
    bool Writable() override { return false; }
    hcnau::core::sdk::PositionType Read(void* buffer, hcnau::core::sdk::PositionType readBytes) override;
    hcnau::core::sdk::PositionType Write(void* buffer, hcnau::core::sdk::PositionType writeBytes) override { return 0; }
    bool SetPosition(hcnau::core::sdk::PositionType position) override;
    hcnau::core::sdk::PositionType Position() override;
    bool Seekable() override { return true; }
    bool Eof() override;
    long Length() override;
    const char* Type() override;
    const char* Uri() override;
    bool CanPrefetch() override { return true; }

private:
    FILE* file;
    std::string uri;
    std::string extension;
    long filesize;
};
