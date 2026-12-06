#pragma once
#include "Global.h"
#include "ACHook.h"
#include "ObjectBlockAllocator.h"
#include "Log.h"
#include "HandleManager.h"

#include <cstring>
#include <cstdio>

// =============================================================================
// Custom FastLoadSerializer - reads fastload data from a raw file/buffer
// Based on PS3 IDB reverse engineering (32-bit struct layout matches PC)
//
// USAGE:
//   CustomFastLoadSerializer serializer;
//   serializer.InitFromFile("path/to/data.bin", totalDataSize);
//   // Now pass &serializer.m_Serializer to game functions that expect
//   // a FastLoadSerializer*, or call ReadFromStream / read inline.
//   serializer.Shutdown();
// =============================================================================

// =============================================================================
// BinStream - reconstructed virtual interface
//
// IMPORTANT: MSVC vtable ABI has ONE destructor slot (scalar deleting dtor),
// while GCC/PS3 has TWO. This shifts all subsequent indices by -1 on MSVC.
//
// GCC (PS3):   vptr[0]=dtor1, vptr[1]=dtor2, vptr[2]=SwitchStream, ... vptr[10]=ReadBuffer
// MSVC (PC):   vptr[0]=dtor,  vptr[1]=SwitchStream, ...                vptr[9]=ReadBuffer
//
// By declaring virtuals in the correct order in C++, the compiler generates
// the right vtable automatically - we don't need to care about indices.
// =============================================================================

struct BinMark {
    uint32_t m_Position;
};

struct StreamInfo;
struct PreSerializationInfo;
struct ClassSerializer;

class BinStream {
public:
    virtual ~BinStream() {}

    virtual void  SwitchStream(StreamInfo* info, uint64_t id) {}
    virtual void  PreSerializationPreparation(PreSerializationInfo*) {}
    virtual bool  IsEmpty() { return false; }
    virtual void  GetStreamSize(uint32_t& size, uint32_t& compressedSize) { size = m_Size; compressedSize = m_CompressedSize; }
    virtual void  Read(uint8_t* val) {}
    virtual void  Read(uint16_t* val) {}
    virtual void  Read(uint32_t* val) {}
    virtual void  Read(uint64_t* val) {}
    virtual void  ReadBuffer(void* dest, uint32_t size) {} // <-- THE critical one
    virtual bool  CanRead(uint32_t size) { return false; }
    virtual void  Write_uint8_t(uint8_t val) {}
    virtual void  Write_uint16_t(uint16_t val) {}
    virtual void  Write_uint32_t(uint32_t val) {}
    virtual void  Write_uint64_t(uint64_t val) {}
    virtual void  WriteBuffer(const void* src, uint32_t size) {}
    virtual void  Skip(uint32_t bytes) {}
    virtual uint32_t   GetPosition() { return 0; }
    virtual void  Rewind(uint32_t amount) {}
    virtual BinMark* Mark() { return nullptr; }
    virtual void  GoToMark(BinMark* mark) {}
    virtual void  RemoveMark(BinMark* mark) {}
    virtual void  ReturnFromMark() {}
    virtual uint32_t   SizeFromMark(BinMark* mark) { return 0; }
    virtual void  WriteMark(BinMark* mark) {}
    virtual void  ReadMark(BinMark** mark) {}
    virtual void  Flush() {}
    virtual void  Prefetch(uint32_t size) {}
    virtual void  Close() {}

    // --- data members (0x14 = 20 bytes total) ---
    // vptr is at 0x00 (implicit, 4 bytes)
    uint32_t             m_Flags = 0;            // 0x04 - bitfield: m_BigEndian:1, m_Aligned:1, m_AlignCrap:30
    uint32_t             m_Size = 0;             // 0x08
    uint32_t             m_CompressedSize = 0;   // 0x0C
    ClassSerializer* m_ClassSerializer = nullptr; // 0x10
};

// =============================================================================
// FileBinStream - reads sequentially from a file on disk
// Only ReadBuffer() matters for FastLoadSerializer usage.
// =============================================================================

class FileBinStream : public BinStream {
public:
    FILE* m_File = nullptr;
    uint32_t   m_FileSize = 0;
    uint32_t   m_Position = 0;

    FileBinStream() : m_File(nullptr), m_FileSize(0), m_Position(0) {
        m_Flags = 0;           // little-endian, not aligned
        m_Size = 0;
        m_CompressedSize = 0;
        m_ClassSerializer = nullptr;
    }

    ~FileBinStream() override {
        CloseFile();
    }

    bool OpenFile(const char* path) {
        m_File = fopen(path, "rb");
        if (!m_File) return false;

        fseek(m_File, 0, SEEK_END);
        m_FileSize = (uint32_t)ftell(m_File);
        fseek(m_File, 0, SEEK_SET);
        m_Position = 0;
        m_Size = m_FileSize;
        return true;
    }

    void CloseFile() {
        if (m_File) {
            fclose(m_File);
            m_File = nullptr;
        }
    }

    // -- The only method FastLoadSerializer actually calls --
    void ReadBuffer(void* dest, uint32_t size) override {
        if (m_File && size > 0) {
            size_t bytesRead = fread(dest, 1, size, m_File);
            m_Position += (uint32_t)bytesRead;
            // Pad remainder with zeros if we hit EOF
            if (bytesRead < size) {
                memset((uint8_t*)dest + bytesRead, 0, size - bytesRead);
            }
        }
    }

    // -- Optional overrides for completeness if the game calls these --
    void Read(uint8_t* val)  override { ReadBuffer(val, 1); }
    void Read(uint16_t* val) override { ReadBuffer(val, 2); }
    void Read(uint32_t* val) override { ReadBuffer(val, 4); }
    void Read(uint64_t* val) override { ReadBuffer(val, 8); }
    bool IsEmpty()      override { return !m_File || m_Position >= m_FileSize; }
    bool CanRead(uint32_t s) override { return m_File && (m_Position + s) <= m_FileSize; }
    uint32_t  GetPosition()  override { return m_Position; }
    void Skip(uint32_t bytes) override {
        if (m_File) {
            fseek(m_File, bytes, SEEK_CUR);
            m_Position += bytes;
        }
    }
    void Close() override { CloseFile(); }
};

// =============================================================================
// MemoryBinStream - reads from an in-memory buffer
// Useful for reading already-decompressed fastload data.
// =============================================================================

class MemoryBinStream : public BinStream {
public:
    const uint8_t* m_Data = nullptr;
    uint32_t       m_DataSize = 0;
    uint32_t       m_Position = 0;

    MemoryBinStream() : m_Data(nullptr), m_DataSize(0), m_Position(0) {
        m_Flags = 0;
        m_Size = 0;
        m_CompressedSize = 0;
        m_ClassSerializer = nullptr;
    }

    void SetBuffer(const void* data, uint32_t size) {
        m_Data = (const uint8_t*)data;
        m_DataSize = size;
        m_Position = 0;
        m_Size = size;
    }

    void ReadBuffer(void* dest, uint32_t size) override {
        uint32_t avail = (m_Position < m_DataSize) ? (m_DataSize - m_Position) : 0;
        uint32_t toCopy = (size < avail) ? size : avail;
        if (toCopy > 0) {
            memcpy(dest, m_Data + m_Position, toCopy);
            m_Position += toCopy;
        }
        if (toCopy < size) {
            memset((uint8_t*)dest + toCopy, 0, size - toCopy);
        }
    }

    void Read(uint8_t* val)  override { ReadBuffer(val, 1); }
    void Read(uint16_t* val) override { ReadBuffer(val, 2); }
    void Read(uint32_t* val) override { ReadBuffer(val, 4); }
    void Read(uint64_t* val) override { ReadBuffer(val, 8); }
    bool IsEmpty()      override { return !m_Data || m_Position >= m_DataSize; }
    bool CanRead(uint32_t s) override { return m_Data && (m_Position + s) <= m_DataSize; }
    uint32_t  GetPosition()  override { return m_Position; }
    void Skip(uint32_t b)    override { m_Position += b; }
};

// =============================================================================
// FastLoadSerializer - exact binary layout (0x3C = 60 bytes)
//
// This is a POD struct matching the game's memory layout.
// Do NOT add virtual functions or inheritance.
// =============================================================================

struct IFastLoadFilter;      // opaque
struct FastLoadManager;      // opaque
struct BlockAllocatorInfo;    // opaque

struct FastLoadSerializer {
    /* 0x00 */ IFastLoadFilter* m_Filter;
    /* 0x04 */ FastLoadManager* m_FastLoadManager;
    /* 0x08 */ void* m_BlockAllocator;
    /* 0x0C */ BlockAllocatorInfo* m_BlockAllocatorInfo;
    /* 0x10 */ uint8_t* m_CurrentBuffer;
    /* 0x14 */ uint8_t* m_CurrentDataPtr;
    /* 0x18 */ uint8_t* m_BufferEnd;
    /* 0x1C */ BinStream* m_Stream;
    /* 0x20 */ uint32_t                   m_SizeToRead;
    /* 0x24 */ BigArray<uint8_t>      m_LoadBuffer;       // 12 bytes
    /* 0x30 */ uint32_t                   m_SizeLeftToRead;
    /* 0x34 */ SmallArray<uint64_t>   m_CurrentIDs;       // 8 bytes
};

// =============================================================================
// CustomFastLoadSerializer - our managed wrapper
// =============================================================================

static const uint32_t FASTLOAD_BUFFER_SIZE = 0xC000;  // 48KB, same as game
static const uint32_t FASTLOAD_READ_CHUNK = 0x8000;  // 32KB max per ReadFromStream

// =============================================================================
// Dummy FastLoadManager - just enough to not crash.
//
// GetInitMarkers() reads m_FastLoadManager->m_Initializer (offset 0x70).
// The Initializer contains 16 BigArray<CallbackInfo> (12 bytes each = 192 bytes)
// followed by m_NbPhases(4) and m_Allocator(4) = 200 bytes total.
// GetInitMarkers reads the m_Size (uint16_t) of each of the 16 arrays as a "marker".
// RegisterForInit() writes into the same Initializer arrays.
//
// A zeroed buffer satisfies both: empty arrays, zero markers.
// =============================================================================

static const uint32_t FAKE_FASTLOAD_MANAGER_SIZE = 0x1A8;  // 424 bytes, full struct size

class CustomFastLoadSerializer {
public:
    FastLoadSerializer m_Serializer;
    uint8_t* m_BufferAlloc;      // our owned read buffer
    BinStream* m_OwnedStream;      // stream we created (for cleanup)
    uint8_t* m_DummyManager;     // fake FastLoadManager to prevent crashes

    CustomFastLoadSerializer()
        : m_BufferAlloc(nullptr), m_OwnedStream(nullptr), m_DummyManager(nullptr) {
        memset(&m_Serializer, 0, sizeof(m_Serializer));
    }

    ~CustomFastLoadSerializer() {
        Shutdown();
    }

    // -------------------------------------------------------------------------
    // Initialize from a file path.
    // 'dataSize' = total bytes of serialized object data to read from the file.
    // If 0, uses the entire file size.
    // -------------------------------------------------------------------------
    bool InitFromFile(const char* path, uint32_t dataSize = 0) {
        auto* stream = new FileBinStream();
        if (!stream->OpenFile(path)) {
            delete stream;
            return false;
        }

        if (dataSize == 0)
            dataSize = stream->m_FileSize;

        m_OwnedStream = stream;
        InitSerializer(stream, dataSize);
        return true;
    }

    // -------------------------------------------------------------------------
    // Initialize from an in-memory buffer (e.g. already-decompressed data).
    // -------------------------------------------------------------------------
    bool InitFromMemory(const void* data, uint32_t dataSize) {
        auto* stream = new MemoryBinStream();
        stream->SetBuffer(data, dataSize);
        m_OwnedStream = stream;
        InitSerializer(stream, dataSize);
        return true;
    }

    // -------------------------------------------------------------------------
    // Initialize with an externally-managed BinStream.
    // Caller is responsible for the stream's lifetime.
    // -------------------------------------------------------------------------
    void InitFromStream(BinStream* stream, uint32_t dataSize) {
        m_OwnedStream = nullptr;  // not owned by us
        InitSerializer(stream, dataSize);
    }

    // -------------------------------------------------------------------------
    // Clean up
    // -------------------------------------------------------------------------
    void Shutdown() {
        if (m_BufferAlloc) {
            delete[] m_BufferAlloc;
            m_BufferAlloc = nullptr;
        }
        if (m_OwnedStream) {
            delete m_OwnedStream;
            m_OwnedStream = nullptr;
        }
        if (m_DummyManager) {
            delete[] m_DummyManager;
            m_DummyManager = nullptr;
        }
        memset(&m_Serializer, 0, sizeof(m_Serializer));
    }

    // -------------------------------------------------------------------------
    // ReadFromStream - reimplementation of the game's method.
    // Refills the internal buffer from the BinStream.
    // Call this before reading if m_CurrentDataPtr + needed > m_BufferEnd.
    // -------------------------------------------------------------------------
    void ReadFromStream() {
        FastLoadSerializer& s = m_Serializer;

        uint8_t* dataPtr = s.m_CurrentDataPtr;
        uint8_t* bufEnd = s.m_BufferEnd;
        uint8_t* bufStart = s.m_CurrentBuffer;

        // Move unconsumed bytes to start of buffer
        uint32_t remaining = (uint32_t)(bufEnd - dataPtr);
        if (remaining > 0 && dataPtr != bufStart) {
            memmove(bufStart, dataPtr, remaining);
        }

        // Read up to 32KB from the stream
        uint32_t toRead = s.m_SizeLeftToRead;
        if (toRead > FASTLOAD_READ_CHUNK)
            toRead = FASTLOAD_READ_CHUNK;

        if (toRead > 0 && s.m_Stream) {
            s.m_Stream->ReadBuffer(bufStart + remaining, toRead);
        }

        // Update pointers
        s.m_CurrentDataPtr = bufStart;
        s.m_SizeLeftToRead -= toRead;
        s.m_BufferEnd = bufStart + remaining + toRead;
    }

    // -------------------------------------------------------------------------
    // Inline read helpers - mirror what the game does at every read site
    // -------------------------------------------------------------------------
    void EnsureAvailable(uint32_t bytes) {
        if (m_Serializer.m_CurrentDataPtr + bytes > m_Serializer.m_BufferEnd) {
            ReadFromStream();
        }
    }

    uint8_t ReadU8() {
        EnsureAvailable(1);
        uint8_t val = *m_Serializer.m_CurrentDataPtr;
        m_Serializer.m_CurrentDataPtr += 1;
        return val;
    }

    uint16_t ReadU16() {
        EnsureAvailable(2);
        uint16_t val = *(uint16_t*)m_Serializer.m_CurrentDataPtr;
        m_Serializer.m_CurrentDataPtr += 2;
        return val;
    }

    uint32_t ReadU32() {
        EnsureAvailable(4);
        uint32_t val = *(uint32_t*)m_Serializer.m_CurrentDataPtr;
        m_Serializer.m_CurrentDataPtr += 4;
        return val;
    }

    uint64_t ReadU64() {
        EnsureAvailable(8);
        uint64_t val = *(uint64_t*)m_Serializer.m_CurrentDataPtr;
        m_Serializer.m_CurrentDataPtr += 8;
        return val;
    }

    float ReadFloat() {
        EnsureAvailable(4);
        float val = *(float*)m_Serializer.m_CurrentDataPtr;
        m_Serializer.m_CurrentDataPtr += 4;
        return val;
    }

    void ReadBytes(void* dest, uint32_t size) {
        // For large reads, may need multiple refills
        uint8_t* out = (uint8_t*)dest;
        while (size > 0) {
            uint32_t avail = (uint32_t)(m_Serializer.m_BufferEnd - m_Serializer.m_CurrentDataPtr);
            if (avail == 0) {
                ReadFromStream();
                avail = (uint32_t)(m_Serializer.m_BufferEnd - m_Serializer.m_CurrentDataPtr);
                if (avail == 0) break; // stream exhausted
            }
            uint32_t chunk = (size < avail) ? size : avail;
            memcpy(out, m_Serializer.m_CurrentDataPtr, chunk);
            m_Serializer.m_CurrentDataPtr += chunk;
            out += chunk;
            size -= chunk;
        }
    }

    // -------------------------------------------------------------------------
    // Get a pointer to the raw serializer struct, e.g. to pass to game functions
    // -------------------------------------------------------------------------
    FastLoadSerializer* Get() { return &m_Serializer; }

    static HandleContainer* FastLoad(const char* fileName)
    {
        CustomFastLoadSerializer loader;
        if (!loader.InitFromFile(fileName, 0))
        {
            Log::WriteLog("Failed to open file.");
            return nullptr;
        }

        loader.ReadFromStream();

        uint8_t bHasAllocator = loader.ReadU8();

        if (bHasAllocator)
        {
            Log::WriteLog("Files with Object Block Allocator cannot be read.");
            return nullptr;
        }

        uint8_t IsManaged = loader.ReadU8();
        uint64_t ID = loader.ReadU64();
        uint32_t Hash = loader.ReadU32();

        ManagedObject* obj = (ManagedObject*)ObjectBlockAllocator::CreateObject(Hash, ID, 0);

        if (!obj)
        {
            Log::WriteLog("Failed to create object.");
            return nullptr;
        }

        HandleManager* handleManager = HandleManager::GetInstance();

        if (handleManager)
        {
            HandleContainer* handle = handleManager->CreateReference(ID, obj);

            obj->FastLoad(&loader);

            return handle;
        }

        return nullptr;
    }

private:
    void InitSerializer(BinStream* stream, uint32_t dataSize) {
        // Allocate the read buffer (same size as the game: 48KB)
        m_BufferAlloc = new uint8_t[FASTLOAD_BUFFER_SIZE];
        memset(m_BufferAlloc, 0, FASTLOAD_BUFFER_SIZE);

        // Allocate a dummy FastLoadManager (zeroed).
        // GetInitMarkers and RegisterForInit access m_Initializer at offset 0x70.
        // Zeroed memory = empty callback arrays = safe no-op behavior.
        m_DummyManager = new uint8_t[FAKE_FASTLOAD_MANAGER_SIZE];
        memset(m_DummyManager, 0, FAKE_FASTLOAD_MANAGER_SIZE);

        // Initialize the serializer struct exactly as the constructor does
        FastLoadSerializer& s = m_Serializer;
        memset(&s, 0, sizeof(s));

        s.m_Filter = nullptr;
        s.m_FastLoadManager = (FastLoadManager*)m_DummyManager;
        s.m_BlockAllocator = nullptr;
        s.m_BlockAllocatorInfo = nullptr;

        s.m_CurrentBuffer = m_BufferAlloc;
        s.m_CurrentDataPtr = m_BufferAlloc;
        s.m_BufferEnd = m_BufferAlloc;    // empty initially, first read triggers ReadFromStream

        s.m_Stream = stream;
        s.m_SizeToRead = dataSize;
        s.m_SizeLeftToRead = dataSize;

        // m_LoadBuffer - we manage the buffer externally, but set the fields
        // so any game code inspecting it sees valid data
        s.m_LoadBuffer.Set(m_BufferAlloc, FASTLOAD_BUFFER_SIZE, FASTLOAD_BUFFER_SIZE, true, true);

        // m_CurrentIDs starts empty
        s.m_CurrentIDs.SetData(nullptr);
        s.m_CurrentIDs.SetSize(0);
    }
};