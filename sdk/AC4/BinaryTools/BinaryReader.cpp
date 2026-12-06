#include "BinaryReader.h"

BinaryReader::BinaryReader(const char* filename) : file(nullptr), open(false) {
    fopen_s(&file, filename, "rb");
    if (file) {
        open = true;
    }
}

BinaryReader::BinaryReader(const wchar_t* filename) : file(nullptr), open(false) {
    _wfopen_s(&file, filename, L"rb");
    if (file) {
        open = true;
    }
}

BinaryReader::~BinaryReader() {
    close();
}

bool BinaryReader::isOpen() const {
    return open;
}

void BinaryReader::close() {
    if (file) {
        fclose(file);
        file = nullptr;
        open = false;
    }
}

void BinaryReader::ReadBytes(void* buffer, size_t size) {
    if (file && buffer) {
        fread(buffer, 1, size, file);
    }
}

bool BinaryReader::ReadBoolean() {
    bool value;
    ReadBytes(&value, sizeof(value));
    return value;
}

uint8_t BinaryReader::ReadByte() {
    uint8_t value;
    ReadBytes(&value, sizeof(value));
    return value;
}

uint16_t BinaryReader::ReadUInt16() {
    uint16_t value;
    ReadBytes(&value, sizeof(value));
    return value;
}

uint32_t BinaryReader::ReadUInt32() {
    uint32_t value;
    ReadBytes(&value, sizeof(value));
    return value;
}

uint64_t BinaryReader::ReadUInt64() {
    uint64_t value;
    ReadBytes(&value, sizeof(value));
    return value;
}

int8_t BinaryReader::ReadInt8() {
    int8_t value;
    ReadBytes(&value, sizeof(value));
    return value;
}

int16_t BinaryReader::ReadInt16() {
    int16_t value;
    ReadBytes(&value, sizeof(value));
    return value;
}

int32_t BinaryReader::ReadInt32() {
    int32_t value;
    ReadBytes(&value, sizeof(value));
    return value;
}

int64_t BinaryReader::ReadInt64() {
    int64_t value;
    ReadBytes(&value, sizeof(value));
    return value;
}

float BinaryReader::ReadSingle() {
    float value;
    ReadBytes(&value, sizeof(value));
    return value;
}

double BinaryReader::ReadDouble() {
    double value;
    ReadBytes(&value, sizeof(value));
    return value;
}

bool BinaryReader::SetPos(long offset, int origin)
{
    if (file)
    {
        return fseek(file, offset, origin) == 0;
    }

    return false;
}

long BinaryReader::GetPos() {
    if (file)
    {
        return ftell(file);
    }

    return -1;
}

long BinaryReader::GetSize()
{
    long oldPos = GetPos();
    SetPos(0, SEEK_END);
    long fileSize = ftell(file);
    SetPos(oldPos, SEEK_SET);

    if (fileSize != -1)
    {
        return fileSize;
    }

    return 0;
}