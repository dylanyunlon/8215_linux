
#include "LocalFileStream.h"
#include <cstring>

LocalFileStream::LocalFileStream()
: file(nullptr)
, filesize(-1) {
}

LocalFileStream::~LocalFileStream() {
    Close();
}

bool LocalFileStream::Open(const char* uri, hcnau::core::sdk::OpenFlags flags) {
    Close();
    if (!uri || !uri[0]) return false;

    this->uri = uri;

    const char* dot = strrchr(uri, '.');
    this->extension = dot ? (dot + 1) : "";

    this->file = fopen(uri, "rb");
    if (!this->file) return false;

    fseek(this->file, 0, SEEK_END);
    this->filesize = ftell(this->file);
    fseek(this->file, 0, SEEK_SET);

    return true;
}

bool LocalFileStream::Close() {
    FILE* f = this->file;
    this->file = nullptr;
    if (f) {
        fclose(f);
    }
    return true;
}

hcnau::core::sdk::PositionType LocalFileStream::Read(
    void* buffer, hcnau::core::sdk::PositionType readBytes)
{
    FILE* f = this->file;
    if (!f) return 0;
    auto result = (hcnau::core::sdk::PositionType)fread(buffer, 1, (size_t)readBytes, f);
    if (result == 0 && (this->file == nullptr || ferror(f))) {
        return 0;
    }
    return result;
}

bool LocalFileStream::SetPosition(hcnau::core::sdk::PositionType position) {
    if (!this->file) return false;
    return fseek(this->file, (long)position, SEEK_SET) == 0;
}

hcnau::core::sdk::PositionType LocalFileStream::Position() {
    if (!this->file) return 0;
    return (hcnau::core::sdk::PositionType)ftell(this->file);
}

bool LocalFileStream::Eof() {
    if (!this->file) return true;
    return feof(this->file) != 0;
}

long LocalFileStream::Length() {
    return this->filesize;
}

const char* LocalFileStream::Type() {
    return this->extension.c_str();
}

const char* LocalFileStream::Uri() {
    return this->uri.c_str();
}
