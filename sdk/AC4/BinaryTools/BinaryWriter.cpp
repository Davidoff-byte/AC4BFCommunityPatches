#include "BinaryWriter.h"

BinaryWriter::BinaryWriter(const char* filename) : file(nullptr), open(false) {
    fopen_s(&file, filename, "wb");
    if (file) {
        open = true;
    }
}

BinaryWriter::BinaryWriter(const wchar_t* filename) : file(nullptr), open(false) {
    _wfopen_s(&file, filename, L"wb");
    if (file) {
        open = true;
    }
}

BinaryWriter::~BinaryWriter() {
    close();
}

bool BinaryWriter::isOpen() const {
    return open;
}

void BinaryWriter::close() {
    if (file) {
        fclose(file);
        file = nullptr;
        open = false;
    }
}

void BinaryWriter::WriteBytes(const void* buffer, size_t size) {
    if (file && buffer) {
        fwrite(buffer, 1, size, file);
    }
}

void BinaryWriter::WriteBoolean(bool value) {
    WriteBytes(&value, sizeof(value));
}

void BinaryWriter::WriteByte(uint8_t value) {
    WriteBytes(&value, sizeof(value));
}

void BinaryWriter::WriteUInt16(uint16_t value) {
    WriteBytes(&value, sizeof(value));
}

void BinaryWriter::WriteUInt32(uint32_t value) {
    WriteBytes(&value, sizeof(value));
}

void BinaryWriter::WriteUInt64(uint64_t value) {
    WriteBytes(&value, sizeof(value));
}

void BinaryWriter::WriteInt8(int8_t value) {
    WriteBytes(&value, sizeof(value));
}

void BinaryWriter::WriteInt16(int16_t value) {
    WriteBytes(&value, sizeof(value));
}

void BinaryWriter::WriteInt32(int32_t value) {
    WriteBytes(&value, sizeof(value));
}

void BinaryWriter::WriteInt64(int64_t value) {
    WriteBytes(&value, sizeof(value));
}

void BinaryWriter::WriteSingle(float value) {
    WriteBytes(&value, sizeof(value));
}

void BinaryWriter::WriteDouble(double value) {
    WriteBytes(&value, sizeof(value));
}

void BinaryWriter::WriteWCharBuffer(const wchar_t* buffer, size_t size) {
    if (file && buffer) {
        fwrite(buffer, sizeof(wchar_t), size, file);
    }
}

bool BinaryWriter::SetPos(long offset, int origin) {
    if (file) {
        return fseek(file, offset, origin) == 0;
    }
    return false;
}

long BinaryWriter::GetPos() {
    if (file) {
        return ftell(file);
    }
    return -1;
}