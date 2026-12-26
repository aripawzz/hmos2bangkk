typedef unsigned char uint8_t;
typedef int int32_t;
typedef unsigned int uint32_t;
typedef long long int64_t;
typedef unsigned long long uint64_t;
typedef unsigned long size_t;
typedef unsigned long uintptr_t;

extern void *malloc(size_t sz);
extern void free(void *p);
extern void *memcpy(void *dst, const void *src, size_t n);
extern int dup(int fd);
extern int close(int fd);
extern void *mmap(void *addr, size_t len, int prot, int flags, int fd, long off);

typedef struct native_handle {
    int version;
    int numFds;
    int numInts;
    int data[];
} native_handle_t;

typedef const native_handle_t *buffer_handle_t;

typedef struct ARect {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} ARect;

typedef struct AIMapper_MetadataType {
    const char *name;
    int64_t value;
} AIMapper_MetadataType;

typedef struct AIMapper_MetadataTypeDescription {
    AIMapper_MetadataType metadataType;
    const char *description;
    uint8_t isGettable;
    uint8_t isSettable;
    uint8_t reserved[30];
} AIMapper_MetadataTypeDescription;

typedef void (*AIMapper_DumpBufferCallback)(void *ctx, AIMapper_MetadataType type, const void *val, size_t sz);
typedef void (*AIMapper_BeginDumpBufferCallback)(void *ctx);

#define AIMAPPER_ERROR_NONE 0
#define AIMAPPER_ERROR_BAD_BUFFER 1
#define AIMAPPER_ERROR_NO_RESOURCES 2
#define AIMAPPER_ERROR_UNSUPPORTED 3

static int32_t m_importBuffer(const native_handle_t *handle, buffer_handle_t *outBufferHandle) {
    if (!handle || !outBufferHandle || handle->numFds < 1) return AIMAPPER_ERROR_BAD_BUFFER;
    size_t total_ints = (size_t)(handle->numFds + handle->numInts);
    size_t sz = sizeof(native_handle_t) + total_ints * sizeof(int);
    native_handle_t *copy = (native_handle_t *)malloc(sz);
    if (!copy) return AIMAPPER_ERROR_NO_RESOURCES;
    memcpy(copy, handle, sz);
    copy->data[0] = dup(handle->data[0]);
    *outBufferHandle = copy;
    return AIMAPPER_ERROR_NONE;
}

static int32_t m_freeBuffer(buffer_handle_t buffer) {
    if (!buffer) return AIMAPPER_ERROR_NONE;
    if (buffer->numFds >= 1 && buffer->data[0] >= 0) close(buffer->data[0]);
    free((void *)buffer);
    return AIMAPPER_ERROR_NONE;
}

static int32_t m_getTransportSize(buffer_handle_t buffer, uint32_t *outNumFds, uint32_t *outNumInts) {
    if (!buffer) return AIMAPPER_ERROR_BAD_BUFFER;
    if (outNumFds) *outNumFds = (uint32_t)buffer->numFds;
    if (outNumInts) *outNumInts = (uint32_t)buffer->numInts;
    return AIMAPPER_ERROR_NONE;
}

static int32_t m_lock(buffer_handle_t buffer, uint64_t cpuUsage, ARect accessRegion, int acquireFence, void **outData) {
    (void)cpuUsage; (void)accessRegion;
    if (acquireFence >= 0) close(acquireFence);
    if (!buffer || !outData || buffer->numFds < 1) return AIMAPPER_ERROR_BAD_BUFFER;
    const int *ints = &buffer->data[buffer->numFds];
    size_t bsz = (buffer->numInts >= 5 && ints[4] > 0) ? (size_t)ints[4] : (size_t)(1088 * 2400 * 4);
    void *p = mmap((void *)0, bsz, 3 /* PROT_READ|PROT_WRITE */, 1 /* MAP_SHARED */, buffer->data[0], 0);
    if (p == (void *)-1) return AIMAPPER_ERROR_NO_RESOURCES;
    *outData = p;
    return AIMAPPER_ERROR_NONE;
}

static int32_t m_unlock(buffer_handle_t buffer, int *releaseFence) {
    (void)buffer;
    if (releaseFence) *releaseFence = -1;
    return AIMAPPER_ERROR_NONE;
}

static int32_t m_flushLocked(buffer_handle_t buffer) {
    (void)buffer;
    return AIMAPPER_ERROR_NONE;
}

static int32_t m_rereadLocked(buffer_handle_t buffer) {
    (void)buffer;
    return AIMAPPER_ERROR_NONE;
}

static int32_t m_getMetadata(buffer_handle_t buffer, AIMapper_MetadataType type, void *outData, size_t outDataSize) {
    (void)buffer; (void)type; (void)outData; (void)outDataSize;
    return -AIMAPPER_ERROR_UNSUPPORTED;
}

static const char kStdMetaName[53] = "android.hardware.graphics.common.StandardMetadataType";

static int32_t write_std_u64(int64_t type, void *outData, size_t outDataSize, uint64_t val) {
    const size_t total = 8 + 53 + 8 + 8; /* 77 */
    if (outData && outDataSize >= total) {
        uint8_t *p = (uint8_t *)outData;
        uint64_t nlen = 53;
        memcpy(p, &nlen, 8);
        memcpy(p + 8, kStdMetaName, 53);
        memcpy(p + 61, &type, 8);
        memcpy(p + 69, &val, 8);
    }
    return (int32_t)total;
}

static int32_t write_std_u32(int64_t type, void *outData, size_t outDataSize, uint32_t val) {
    const size_t total = 8 + 53 + 8 + 4; /* 73 */
    if (outData && outDataSize >= total) {
        uint8_t *p = (uint8_t *)outData;
        uint64_t nlen = 53;
        memcpy(p, &nlen, 8);
        memcpy(p + 8, kStdMetaName, 53);
        memcpy(p + 61, &type, 8);
        memcpy(p + 69, &val, 4);
    }
    return (int32_t)total;
}

static int32_t m_getStandardMetadata(buffer_handle_t buffer, int64_t standardMetadataType, void *outData, size_t outDataSize) {
    if (!buffer) return -AIMAPPER_ERROR_BAD_BUFFER;
    int w = 1080, h = 2400, fmt = 1, stride = 1088, bsz = 1088 * 2400 * 4;
    if (buffer->numFds >= 1 && buffer->numInts >= 1) {
        const int *ints = &buffer->data[buffer->numFds];
        w = ints[0];
        if (buffer->numInts >= 2) h = ints[1];
        if (buffer->numInts >= 3) fmt = ints[2];
        if (buffer->numInts >= 4) stride = ints[3]; else stride = w;
        if (buffer->numInts >= 5) bsz = ints[4]; else bsz = stride * h * 4;
    }
    switch (standardMetadataType) {
        case 1: /* BUFFER_ID */
            return write_std_u64(1, outData, outDataSize, (uint64_t)(uintptr_t)buffer);
        case 3: /* WIDTH */
            return write_std_u64(3, outData, outDataSize, (uint64_t)(uint32_t)w);
        case 4: /* HEIGHT */
            return write_std_u64(4, outData, outDataSize, (uint64_t)(uint32_t)h);
        case 5: /* LAYER_COUNT */
            return write_std_u64(5, outData, outDataSize, 1ULL);
        case 6: /* PIXEL_FORMAT_REQUESTED */
            return write_std_u32(6, outData, outDataSize, (uint32_t)fmt);
        case 7: /* PIXEL_FORMAT_FOURCC */
            return write_std_u32(7, outData, outDataSize, 0x34324241u /* DRM_FORMAT_ABGR8888 */);
        case 8: /* PIXEL_FORMAT_MODIFIER */
            return write_std_u64(8, outData, outDataSize, 0ULL);
        case 9: /* USAGE */
            return write_std_u64(9, outData, outDataSize, 0x933ULL);
        case 10: /* ALLOCATION_SIZE */
            return write_std_u64(10, outData, outDataSize, (uint64_t)(uint32_t)bsz);
        case 11: /* PROTECTED_CONTENT */
            return write_std_u64(11, outData, outDataSize, 0ULL);
        case 16: /* STRIDE (legacy) */
        case 23: /* STRIDE (Gralloc5 StandardMetadataType::STRIDE) */
            return write_std_u32(standardMetadataType, outData, outDataSize, (uint32_t)stride);
        default:
            return -AIMAPPER_ERROR_UNSUPPORTED;
    }
}

static int32_t m_setMetadata(buffer_handle_t buffer, AIMapper_MetadataType type, const void *metadata, size_t metadataSize) {
    (void)buffer; (void)type; (void)metadata; (void)metadataSize;
    return AIMAPPER_ERROR_NONE;
}

static int32_t m_setStandardMetadata(buffer_handle_t buffer, int64_t standardMetadataType, const void *metadata, size_t metadataSize) {
    (void)buffer; (void)standardMetadataType; (void)metadata; (void)metadataSize;
    return AIMAPPER_ERROR_NONE;
}

static int32_t m_listSupported(const AIMapper_MetadataTypeDescription **outList, size_t *outCount) {
    if (outList) *outList = (void *)0;
    if (outCount) *outCount = 0;
    return AIMAPPER_ERROR_NONE;
}

static int32_t m_dumpBuffer(buffer_handle_t buffer, AIMapper_DumpBufferCallback cb, void *ctx) {
    (void)buffer; (void)cb; (void)ctx;
    return AIMAPPER_ERROR_NONE;
}

static int32_t m_dumpAllBuffers(AIMapper_BeginDumpBufferCallback beginCb, AIMapper_DumpBufferCallback cb, void *ctx) {
    (void)beginCb; (void)cb; (void)ctx;
    return AIMAPPER_ERROR_NONE;
}

static int32_t m_getReservedRegion(buffer_handle_t buffer, void **outRegion, uint64_t *outSize) {
    (void)buffer;
    if (outRegion) *outRegion = (void *)0;
    if (outSize) *outSize = 0;
    return AIMAPPER_ERROR_UNSUPPORTED;
}

typedef struct AIMapperV5 {
    int32_t (*importBuffer)(const native_handle_t *, buffer_handle_t *);
    int32_t (*freeBuffer)(buffer_handle_t);
    int32_t (*getTransportSize)(buffer_handle_t, uint32_t *, uint32_t *);
    int32_t (*lock)(buffer_handle_t, uint64_t, ARect, int, void **);
    int32_t (*unlock)(buffer_handle_t, int *);
    int32_t (*flushLockedBuffer)(buffer_handle_t);
    int32_t (*rereadLockedBuffer)(buffer_handle_t);
    int32_t (*getMetadata)(buffer_handle_t, AIMapper_MetadataType, void *, size_t);
    int32_t (*getStandardMetadata)(buffer_handle_t, int64_t, void *, size_t);
    int32_t (*setMetadata)(buffer_handle_t, AIMapper_MetadataType, const void *, size_t);
    int32_t (*setStandardMetadata)(buffer_handle_t, int64_t, const void *, size_t);
    int32_t (*listSupportedMetadataTypes)(const AIMapper_MetadataTypeDescription **, size_t *);
    int32_t (*dumpBuffer)(buffer_handle_t, AIMapper_DumpBufferCallback, void *);
    int32_t (*dumpAllBuffers)(AIMapper_BeginDumpBufferCallback, AIMapper_DumpBufferCallback, void *);
    int32_t (*getReservedRegion)(buffer_handle_t, void **, uint64_t *);
} AIMapperV5;

typedef struct AIMapper {
    uint32_t version;
    AIMapperV5 v5;
} AIMapper;

static AIMapper g_mapper = {
    5,
    {
        m_importBuffer,
        m_freeBuffer,
        m_getTransportSize,
        m_lock,
        m_unlock,
        m_flushLocked,
        m_rereadLocked,
        m_getMetadata,
        m_getStandardMetadata,
        m_setMetadata,
        m_setStandardMetadata,
        m_listSupported,
        m_dumpBuffer,
        m_dumpAllBuffers,
        m_getReservedRegion,
    }
};

int32_t AIMapper_loadIMapper(AIMapper **outImplementation) {
    if (outImplementation) *outImplementation = &g_mapper;
    return AIMAPPER_ERROR_NONE;
}
