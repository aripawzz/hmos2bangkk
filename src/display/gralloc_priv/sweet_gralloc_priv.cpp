/*
 * Clean libgralloc_priv.z.so replacement for HarmonyOS on Adreno/DRM dumb buffers.
 *
 * The stock Kirin vendor libgralloc_priv.z.so imported private symbols
 * (gralloc::GrallocAttrBufferMgr::*) from Kirin's libdisplay_buffer_vdi_impl.z.so,
 * which broke dynamic linking of photos, codec_host, media_analysis_service,
 * libjpeg_vdi_impl.z.so, lib_camerabuffer.so, and libmediacomm.z.so against our
 * SweetBufferVdi implementation.
 *
 * License: Apache-2.0
 */
#include <cstdint>
#include <cstring>
#include <vector>

#include "buffer_handle.h"

struct private_handle_t;

namespace gralloc {

struct overlay_metadata_s;
struct overlay_dyn_metadata_s;

struct PrivHandle {
    uint8_t raw[0xd8];
};
static_assert(sizeof(PrivHandle) == 0xd8, "PrivHandle must fit caller stack alloc");

class GrallocPrivItf {
public:
    GrallocPrivItf(BufferHandle *handle);
    virtual ~GrallocPrivItf();

    const PrivHandle *getBufferOptions() const;
    static void DumpPrivHandle(BufferHandle *handle);
    static bool IsPrivHandle(BufferHandle *handle);
    static void *AttrBufferMap(BufferHandle *handle, bool uncached);
    static int32_t AttrBufferUnmap(BufferHandle *handle);
    static int32_t AllocAttrBuffer(BufferHandle *handle);
    static int32_t AttrBufferRead(BufferHandle *handle, uint32_t type, int32_t *val);
    static int32_t AttrBufferWrite(BufferHandle *handle, uint32_t type, const int32_t *val);
    static int32_t SetMetadata(const BufferHandle *handle, uint32_t key, const std::vector<uint8_t> &value);
    static int32_t GetMetadata(const BufferHandle *handle, uint32_t key, std::vector<uint8_t> &value);
    static int32_t ListMetadataKeys(const BufferHandle *handle, std::vector<uint32_t> &keys);
    static int32_t EraseMetadataKey(const BufferHandle *handle, uint32_t key);
    void *PrivateHandleGetPtr(BufferHandle *handle) const;
    static int32_t PrivateHandleGetOverlayMetadata(BufferHandle *handle, overlay_metadata_s *meta);
    static int32_t PrivateHandleSetOverlayMetadata(BufferHandle *handle, overlay_metadata_s *meta);
    static int32_t PrivateHandleGetOverlayDynMetadata(BufferHandle *handle, overlay_dyn_metadata_s *meta);
    static int32_t PrivateHandleSetOverlayDynMetadata(BufferHandle *handle, overlay_dyn_metadata_s *meta);

private:
    PrivHandle priv_{};
};

static_assert(sizeof(GrallocPrivItf) == 0xe0, "GrallocPrivItf ABI size mismatch");

GrallocPrivItf::GrallocPrivItf(BufferHandle *handle)
{
    memset(&priv_, 0, sizeof(priv_));
    if (!handle) {
        return;
    }
    auto write_u32 = [this](size_t off, uint32_t v) {
        memcpy(priv_.raw + off, &v, sizeof(v));
    };
    auto write_u64 = [this](size_t off, uint64_t v) {
        memcpy(priv_.raw + off, &v, sizeof(v));
    };
    /* Match layout offsets used by GrallocPrivItf::C2:
     * +0x00 fd, +0x08 virAddr, +0x10 size, +0x18 width, +0x1c height,
     * +0x28 format, +0x2c stride, +0x30 fd(64), +0x38 usage */
    write_u32(0x00, static_cast<uint32_t>(handle->fd));
    write_u64(0x08, reinterpret_cast<uintptr_t>(handle->virAddr));
    write_u32(0x10, static_cast<uint32_t>(handle->size));
    write_u32(0x18, static_cast<uint32_t>(handle->width));
    write_u32(0x1c, static_cast<uint32_t>(handle->height));
    write_u32(0x28, static_cast<uint32_t>(handle->format));
    write_u32(0x2c, static_cast<uint32_t>(handle->stride));
    write_u64(0x30, static_cast<uint64_t>(static_cast<int64_t>(handle->fd)));
    write_u64(0x38, handle->usage);
}

GrallocPrivItf::~GrallocPrivItf() = default;

const PrivHandle *GrallocPrivItf::getBufferOptions() const
{
    return &priv_;
}

void GrallocPrivItf::DumpPrivHandle(BufferHandle *handle) { (void)handle; }
bool GrallocPrivItf::IsPrivHandle(BufferHandle *handle) { (void)handle; return false; }
void *GrallocPrivItf::AttrBufferMap(BufferHandle *handle, bool uncached) { (void)handle; (void)uncached; return nullptr; }
int32_t GrallocPrivItf::AttrBufferUnmap(BufferHandle *handle) { (void)handle; return 0; }
int32_t GrallocPrivItf::AllocAttrBuffer(BufferHandle *handle) { (void)handle; return -1; }
int32_t GrallocPrivItf::AttrBufferRead(BufferHandle *handle, uint32_t type, int32_t *val) { (void)handle; (void)type; (void)val; return -1; }
int32_t GrallocPrivItf::AttrBufferWrite(BufferHandle *handle, uint32_t type, const int32_t *val) { (void)handle; (void)type; (void)val; return -1; }

int32_t GrallocPrivItf::SetMetadata(const BufferHandle *handle, uint32_t key, const std::vector<uint8_t> &value)
{
    (void)handle; (void)key; (void)value;
    return -1;
}

int32_t GrallocPrivItf::GetMetadata(const BufferHandle *handle, uint32_t key, std::vector<uint8_t> &value)
{
    (void)handle; (void)key; (void)value;
    return -1;
}

int32_t GrallocPrivItf::ListMetadataKeys(const BufferHandle *handle, std::vector<uint32_t> &keys)
{
    (void)handle;
    keys.clear();
    return -1;
}

int32_t GrallocPrivItf::EraseMetadataKey(const BufferHandle *handle, uint32_t key)
{
    (void)handle; (void)key;
    return -1;
}

void *GrallocPrivItf::PrivateHandleGetPtr(BufferHandle *handle) const
{
    return handle ? handle->virAddr : nullptr;
}

int32_t GrallocPrivItf::PrivateHandleGetOverlayMetadata(BufferHandle *handle, overlay_metadata_s *meta) { (void)handle; (void)meta; return -1; }
int32_t GrallocPrivItf::PrivateHandleSetOverlayMetadata(BufferHandle *handle, overlay_metadata_s *meta) { (void)handle; (void)meta; return -1; }
int32_t GrallocPrivItf::PrivateHandleGetOverlayDynMetadata(BufferHandle *handle, overlay_dyn_metadata_s *meta) { (void)handle; (void)meta; return -1; }
int32_t GrallocPrivItf::PrivateHandleSetOverlayDynMetadata(BufferHandle *handle, overlay_dyn_metadata_s *meta) { (void)handle; (void)meta; return -1; }

int32_t ConvertFormatUsage(const private_handle_t *in, PrivHandle *out)
{
    (void)in; (void)out;
    return -1;
}

void DumpHandle(const private_handle_t *h) { (void)h; }

} // namespace gralloc

extern "C" int convert_buffer_handle(const void *in, BufferHandle **out)
{
    (void)in;
    if (out) {
        *out = nullptr;
    }
    return -1;
}
