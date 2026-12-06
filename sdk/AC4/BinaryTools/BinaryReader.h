#pragma once
#include <stdio.h>
#include <cstdint>
#include <cstring>
#include "../ACHook.h"

class BinaryReader {
private:
    FILE* file = NULL;
    bool open = false;

public:
    BinaryReader(const char* filename);
    BinaryReader(const wchar_t* filename);
    ~BinaryReader();

    bool isOpen() const;
    void close();
    bool ReadBoolean();
    uint8_t ReadByte();
    uint16_t ReadUInt16();
    uint32_t ReadUInt32();
    uint64_t ReadUInt64();
    int8_t ReadInt8();
    int16_t ReadInt16();
    int32_t ReadInt32();
    int64_t ReadInt64();
    float ReadSingle();
    double ReadDouble();
    void ReadBytes(void* buffer, size_t size);

    bool SetPos(long offset, int origin);
    long GetPos();
    long GetSize();
};

