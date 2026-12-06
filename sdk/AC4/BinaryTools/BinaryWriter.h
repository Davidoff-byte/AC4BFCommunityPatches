#pragma once
#include <stdio.h>
#include <cstdint>
#include <cstring>
#include "../ACHook.h"

class BinaryWriter {
private:
    FILE* file = NULL;
    bool open = false;

public:
    BinaryWriter(const char* filename);
    BinaryWriter(const wchar_t* filename);
    ~BinaryWriter();

    bool isOpen() const;
    void close();
    void WriteBytes(const void* buffer, size_t size);
    void WriteBoolean(bool value);
    void WriteByte(uint8_t value);
    void WriteUInt16(uint16_t value);
    void WriteUInt32(uint32_t value);
    void WriteUInt64(uint64_t value);
    void WriteInt8(int8_t value);
    void WriteInt16(int16_t value);
    void WriteInt32(int32_t value);
    void WriteInt64(int64_t value);
    void WriteSingle(float value);
    void WriteDouble(double value);
    void WriteWCharBuffer(const wchar_t* buffer, size_t size);

    bool SetPos(long offset, int origin);
    long GetPos();
};