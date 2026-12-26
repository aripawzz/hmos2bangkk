/*
 * Software Face Auth HDI (ohos.hdi.face_auth.v2_0) for Moto G84 5G (bangkk).
 *
 * Connects to sweet_camera_host's @sweetcam_face abstract socket to receive
 * live front-camera NV21 frames and CamX ANCFD face rectangles. Computes an
 * illumination-normalized 256-D HOG+DoG descriptor per detected face, stores
 * multi-sample templates in /data/vendor/face_auth/templates.bin, and signs
 * user_auth coauth results with our Ed25519 executor key.
 *
 * License: Apache-2.0
 */
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <errno.h>
#include <fcntl.h>
#include <hdf_base.h>
#include <mutex>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "face_auth/v2_0/face_auth_types.h"
#include "face_auth/v2_0/iall_in_one_executor.h"
#include "face_auth/v2_0/iexecutor_callback.h"
#include "face_auth/v2_0/iface_auth_interface.h"
#include "face_auth/v2_0/isa_command_callback.h"
#include "hilog/log.h"
#include "ipc_object_stub.h"
#include "ipc_skeleton.h"
#include "iremote_object.h"
#include "message_option.h"
#include "message_parcel.h"
#include "../../camera/host/surface_min.h"
#include "../../camera/sweetcam_face_proto.h"

extern "C" {
#include "adaptor_algorithm.h"
#include "attribute.h"
#include "buffer.h"
#include "executor_func_common.h"

ResultCode GetAntiBruteInfo(uint64_t t, uint32_t *c, uint64_t *s)
{
    (void)t;
    if (c) *c = 0;
    if (s) *s = 0;
    return RESULT_SUCCESS;
}
int32_t GetNextFailLockoutDuration(uint32_t c)
{
    (void)c;
    return 0;
}
ResultCode GetRemainTimes(uint64_t t, uint32_t *r, uint32_t c)
{
    (void)t;
    (void)c;
    if (r) *r = 5;
    return RESULT_SUCCESS;
}
ResultCode GetSubType(uint64_t t, uint64_t *s)
{
    (void)t;
    if (s) *s = 0;
    return RESULT_SUCCESS;
}
ResultCode ComputeFreezeTime(uint64_t t, uint32_t *f, uint32_t c, uint64_t s)
{
    (void)t;
    (void)c;
    (void)s;
    if (f) *f = 0;
    return RESULT_SUCCESS;
}
}

#undef LOG_DOMAIN
#undef LOG_TAG
#define LOG_DOMAIN 0xD002404
#define LOG_TAG "BANGKK_FACE_HDI"

using namespace OHOS::HDI::FaceAuth::V2_0;

namespace {

constexpr uint16_t FACE_SENSOR_ID = 1;
constexpr uint32_t FACE_EXECUTOR_MATCHER = 0;
constexpr int FEAT_DIM = 256;
constexpr int ENROLL_SAMPLES = 8;
constexpr uint32_t DB_MAGIC = 0x46414345u; /* 'FACE' */
constexpr uint32_t DB_VERSION = 1;

struct FaceTemplate {
    uint64_t templateId = 0;
    uint32_t numSamples = 0;
    float samples[ENROLL_SAMPLES][FEAT_DIM];
};

static const char *g_dbPaths[] = {
    "/data/vendor/face_auth/templates.bin",
    "/data/service/el1/public/face_auth/templates.bin",
    "/data/local/tmp/face_templates.bin",
};

static void EnsureParentDir(const char *path)
{
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", path);
    char *slash = strrchr(tmp, '/');
    if (slash && slash != tmp) {
        *slash = '\0';
        mkdir(tmp, 0770);
    }
}

static void LoadTemplates(std::vector<FaceTemplate> &out)
{
    out.clear();
    for (const char *path : g_dbPaths) {
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        uint32_t hdr[3] = {};
        if (fread(hdr, sizeof(uint32_t), 3, f) == 3 && hdr[0] == DB_MAGIC && hdr[1] == DB_VERSION && hdr[2] <= 16) {
            out.resize(hdr[2]);
            size_t rd = fread(out.data(), sizeof(FaceTemplate), hdr[2], f);
            if (rd != hdr[2]) {
                out.clear();
            }
            fclose(f);
            HILOG_WARN(LOG_CORE, "Loaded %{public}zu face templates from %{public}s", out.size(), path);
            return;
        }
        fclose(f);
    }
}

static bool SaveTemplates(const std::vector<FaceTemplate> &list)
{
    for (const char *path : g_dbPaths) {
        EnsureParentDir(path);
        std::string tmp = std::string(path) + ".tmp";
        FILE *f = fopen(tmp.c_str(), "wb");
        if (!f) continue;
        uint32_t hdr[3] = { DB_MAGIC, DB_VERSION, static_cast<uint32_t>(list.size()) };
        bool ok = fwrite(hdr, sizeof(uint32_t), 3, f) == 3;
        if (ok && !list.empty()) {
            ok = fwrite(list.data(), sizeof(FaceTemplate), list.size(), f) == list.size();
        }
        fflush(f);
        fsync(fileno(f));
        fclose(f);
        if (ok && rename(tmp.c_str(), path) == 0) {
            chmod(path, 0664);
            HILOG_WARN(LOG_CORE, "Saved %{public}zu face templates to %{public}s", list.size(), path);
            return true;
        }
        unlink(tmp.c_str());
    }
    HILOG_ERROR(LOG_CORE, "Failed to save face templates to any storage path");
    return false;
}

static uint64_t NewTemplateId(const std::vector<FaceTemplate> &existing)
{
    uint64_t tid = 0;
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        (void)read(fd, &tid, sizeof(tid));
        close(fd);
    }
    if (tid == 0) {
        tid = static_cast<uint64_t>(time(nullptr)) ^ 0x5A3C91F7ull;
    }
    tid &= 0x7FFFFFFFFFFFFFFFull;
    if (tid == 0) tid = 1;
    for (const auto &e : existing) {
        if (e.templateId == tid) tid++;
    }
    return tid;
}

/* Rotate raw sensor Y plane (w x h) to upright portrait (uw x uh) based on sensor orientation (270 for front) */
static void RotateYToUpright(const uint8_t *src, int w, int h, int orient,
                             std::vector<uint8_t> &dst, int &uw, int &uh)
{
    if (orient == 270) {
        uw = h;
        uh = w;
        dst.resize(static_cast<size_t>(uw) * uh);
        for (int y = 0; y < uh; y++) {
            for (int x = 0; x < uw; x++) {
                /* 270 deg CCW + horizontal mirror for front camera */
                int sx = w - 1 - y;
                int sy = h - 1 - x;
                dst[static_cast<size_t>(y) * uw + x] = src[static_cast<size_t>(sy) * w + sx];
            }
        }
    } else if (orient == 90) {
        uw = h;
        uh = w;
        dst.resize(static_cast<size_t>(uw) * uh);
        for (int y = 0; y < uh; y++) {
            for (int x = 0; x < uw; x++) {
                int sx = y;
                int sy = h - 1 - x;
                dst[static_cast<size_t>(y) * uw + x] = src[static_cast<size_t>(sy) * w + sx];
            }
        }
    } else {
        uw = w;
        uh = h;
        dst.assign(src, src + static_cast<size_t>(w) * h);
    }
}

/* Map sensor active-array face rectangle into upright portrait coordinates */
static void MapFaceRect(const sc_face_frame_hdr &hdr, int uw, int uh,
                        int &rx0, int &ry0, int &rx1, int &ry1)
{
    if (hdr.active_w <= 0 || hdr.active_h <= 0) {
        rx0 = uw / 4;
        ry0 = uh / 5;
        rx1 = (uw * 3) / 4;
        ry1 = (uh * 4) / 5;
        return;
    }
    float nx0 = static_cast<float>(hdr.face_rect[0]) / hdr.active_w;
    float ny0 = static_cast<float>(hdr.face_rect[1]) / hdr.active_h;
    float nx1 = static_cast<float>(hdr.face_rect[2]) / hdr.active_w;
    float ny1 = static_cast<float>(hdr.face_rect[3]) / hdr.active_h;
    float ux0, uy0, ux1, uy1;
    if (hdr.orientation == 270) {
        ux0 = 1.0f - ny1;
        ux1 = 1.0f - ny0;
        uy0 = 1.0f - nx1;
        uy1 = 1.0f - nx0;
    } else if (hdr.orientation == 90) {
        ux0 = 1.0f - ny1;
        ux1 = 1.0f - ny0;
        uy0 = nx0;
        uy1 = nx1;
    } else {
        ux0 = nx0; ux1 = nx1; uy0 = ny0; uy1 = ny1;
    }
    rx0 = std::max(0, std::min(uw - 1, static_cast<int>(ux0 * uw)));
    rx1 = std::max(rx0 + 1, std::min(uw, static_cast<int>(ux1 * uw)));
    ry0 = std::max(0, std::min(uh - 1, static_cast<int>(uy0 * uh)));
    ry1 = std::max(ry0 + 1, std::min(uh, static_cast<int>(uy1 * uh)));
}

/* Extract a 256-D illumination-normalized HOG+DoG descriptor from face ROI */
static bool ExtractDescriptor(const uint8_t *img, int uw, int uh,
                              int rx0, int ry0, int rx1, int ry1,
                              float out[FEAT_DIM], float &outMean, float &outStd)
{
    int rw = rx1 - rx0;
    int rh = ry1 - ry0;
    if (rw < 24 || rh < 24) return false;

    /* Shrink 10% inward to focus on eyes/nose/mouth and ignore background */
    int ix0 = rx0 + rw / 10;
    int iy0 = ry0 + rh / 10;
    int iw = std::max(16, rw - (rw / 5));
    int ih = std::max(16, rh - (rh / 5));

    constexpr int S = 32;
    float patch[S][S];
    double sum = 0.0, sum2 = 0.0;
    for (int y = 0; y < S; y++) {
        float sy = iy0 + (y + 0.5f) * ih / S;
        int y0 = std::max(0, std::min(uh - 1, static_cast<int>(sy)));
        int y1 = std::min(uh - 1, y0 + 1);
        float fy = sy - y0;
        for (int x = 0; x < S; x++) {
            float sx = ix0 + (x + 0.5f) * iw / S;
            int x0 = std::max(0, std::min(uw - 1, static_cast<int>(sx)));
            int x1 = std::min(uw - 1, x0 + 1);
            float fx = sx - x0;
            float v00 = img[static_cast<size_t>(y0) * uw + x0];
            float v10 = img[static_cast<size_t>(y0) * uw + x1];
            float v01 = img[static_cast<size_t>(y1) * uw + x0];
            float v11 = img[static_cast<size_t>(y1) * uw + x1];
            float v = (v00 * (1.0f - fx) + v10 * fx) * (1.0f - fy) +
                      (v01 * (1.0f - fx) + v11 * fx) * fy;
            patch[y][x] = v;
            sum += v;
            sum2 += v * v;
        }
    }
    double mean = sum / (S * S);
    double var = std::max(0.0, sum2 / (S * S) - mean * mean);
    double stddev = std::sqrt(var);
    outMean = static_cast<float>(mean);
    outStd = static_cast<float>(stddev);
    if (stddev < 14.0) {
        return false;
    }

    /* Local contrast normalization (5x5 neighborhood DoG) for lighting invariance */
    float norm[S][S];
    for (int y = 0; y < S; y++) {
        for (int x = 0; x < S; x++) {
            float lsum = 0.0f;
            int cnt = 0;
            for (int dy = -2; dy <= 2; dy++) {
                int ny = std::max(0, std::min(S - 1, y + dy));
                for (int dx = -2; dx <= 2; dx++) {
                    int nx = std::max(0, std::min(S - 1, x + dx));
                    lsum += patch[ny][nx];
                    cnt++;
                }
            }
            norm[y][x] = (patch[y][x] - lsum / cnt) / static_cast<float>(stddev + 1.0);
        }
    }

    /* 4x4 grid of 8x8 cells: each cell emits 8 signed-orientation gradient bins + 8 spatial sub-means = 16 dims */
    memset(out, 0, sizeof(float) * FEAT_DIM);
    for (int cy = 0; cy < 4; cy++) {
        for (int cx = 0; cx < 4; cx++) {
            int base = (cy * 4 + cx) * 16;
            for (int py = 0; py < 8; py++) {
                int y = cy * 8 + py;
                int ym = std::max(0, y - 1);
                int yp = std::min(S - 1, y + 1);
                for (int px = 0; px < 8; px++) {
                    int x = cx * 8 + px;
                    int xm = std::max(0, x - 1);
                    int xp = std::min(S - 1, x + 1);
                    float gx = norm[y][xp] - norm[y][xm];
                    float gy = norm[yp][x] - norm[ym][x];
                    float mag = std::sqrt(gx * gx + gy * gy);
                    float ang = std::atan2(gy, gx); /* -pi..pi */
                    int bin = static_cast<int>((ang + 3.14159265f) * (8.0f / 6.2831853f)) & 7;
                    out[base + bin] += mag;
                    /* 2x4 spatial mean grid inside the 8x8 cell */
                    int sbin = (py / 2) * 2 + (px / 4);
                    out[base + 8 + sbin] += norm[y][x] * 0.25f;
                }
            }
        }
    }

    /* L2 normalize */
    float n2 = 0.0f;
    for (int i = 0; i < FEAT_DIM; i++) n2 += out[i] * out[i];
    float inv = (n2 > 1e-8f) ? (1.0f / std::sqrt(n2)) : 0.0f;
    for (int i = 0; i < FEAT_DIM; i++) out[i] *= inv;
    return inv > 0.0f;
}

static float CosineSim(const float a[FEAT_DIM], const float b[FEAT_DIM])
{
    float dot = 0.0f;
    for (int i = 0; i < FEAT_DIM; i++) dot += a[i] * b[i];
    return dot;
}

/* Callback stub handed to FaceAuthService::BeginCapture (SA 942) so FACE_AUTH_SA
 * opens the front camera (lcam002) and renders live preview into Settings' surface. */
class FaceCaptureCallbackStub : public OHOS::IPCObjectStub {
public:
    FaceCaptureCallbackStub() : OHOS::IPCObjectStub(u"ohos.UserIam.FaceAuth.CaptureCallback") {}
    ~FaceCaptureCallbackStub() override = default;

    int OnRemoteRequest(uint32_t code, OHOS::MessageParcel &data, OHOS::MessageParcel &reply,
                        OHOS::MessageOption &option) override
    {
        (void)option;
        std::u16string desc = data.ReadInterfaceToken();
        if (desc != u"ohos.UserIam.FaceAuth.CaptureCallback") {
            return -1;
        }
        switch (code) {
            case 1: { /* GetSettings(cameraAbility) -> (ret, cameraSettings) */
                std::vector<uint8_t> ability;
                (void)data.ReadUInt8Vector(&ability);
                reply.WriteInt32(0);
                reply.WriteUInt8Vector(ability);
                HILOG_WARN(LOG_CORE, "CaptureCallback::GetSettings abilityLen=%{public}zu", ability.size());
                return 0;
            }
            case 2: { /* SetSecureSeqId(seqId) -> (ret) */
                uint64_t seqId = 0;
                (void)data.ReadUint64(seqId);
                reply.WriteInt32(0);
                return 0;
            }
            case 3: { /* OnError(resultCode) -> (ret) */
                int32_t errCode = 0;
                (void)data.ReadInt32(errCode);
                HILOG_WARN(LOG_CORE, "CaptureCallback::OnError code=%{public}d", errCode);
                reply.WriteInt32(0);
                return 0;
            }
            default:
                return OHOS::IPCObjectStub::OnRemoteRequest(code, data, reply, option);
        }
    }
};

static OHOS::sptr<OHOS::IRemoteObject> GetFaceAuthSaRemote()
{
    OHOS::sptr<OHOS::IRemoteObject> samgr = OHOS::IPCSkeleton::GetContextObject();
    if (samgr == nullptr) {
        HILOG_ERROR(LOG_CORE, "GetFaceAuthSaRemote: samgr is null");
        return nullptr;
    }
    const char16_t *tokens[] = { u"ohos.samgr.accessToken", u"OHOS.ISystemAbilityManager" };
    for (const char16_t *tok : tokens) {
        OHOS::MessageParcel data;
        OHOS::MessageParcel reply;
        OHOS::MessageOption opt;
        if (!data.WriteInterfaceToken(tok) || !data.WriteInt32(942 /* SUBSYS_USERIAM_SYS_ABILITY_FACEAUTH */)) {
            continue;
        }
        int rc = samgr->SendRequest(2 /* CHECK_SYSTEM_ABILITY_TRANSACTION */, data, reply, opt);
        if (rc == 0) {
            OHOS::sptr<OHOS::IRemoteObject> obj = reply.ReadRemoteObject();
            if (obj != nullptr) {
                return obj;
            }
        }
    }
    HILOG_ERROR(LOG_CORE, "GetFaceAuthSaRemote: failed to lookup SA 942");
    return nullptr;
}

static bool SaBeginCapture(uint64_t scheduleId, const OHOS::sptr<OHOS::IRemoteObject> &cb)
{
    auto sa = GetFaceAuthSaRemote();
    if (sa == nullptr || cb == nullptr) {
        return false;
    }
    OHOS::MessageParcel data;
    OHOS::MessageParcel reply;
    OHOS::MessageOption opt;
    if (!data.WriteInterfaceToken(u"ohos.faceauth.IFaceAuth") ||
        !data.WriteUint64(scheduleId) ||
        !data.WriteBool(true /* needPreview */) ||
        !data.WriteUint32(0 /* streamCount: 0 -> non-secure preview */) ||
        !data.WriteRemoteObject(cb)) {
        return false;
    }
    int rc = sa->SendRequest(2 /* FaceAuthBeginCapture */, data, reply, opt);
    int32_t ret = (rc == 0) ? reply.ReadInt32() : -1;
    HILOG_WARN(LOG_CORE, "SaBeginCapture scheduleId=%{public}llu ipc=%{public}d ret=%{public}d",
               (unsigned long long)scheduleId, rc, ret);
    return rc == 0 && ret == 0;
}

static void SaEndCapture(uint64_t scheduleId)
{
    auto sa = GetFaceAuthSaRemote();
    if (sa == nullptr) {
        return;
    }
    OHOS::MessageParcel data;
    OHOS::MessageParcel reply;
    OHOS::MessageOption opt;
    if (!data.WriteInterfaceToken(u"ohos.faceauth.IFaceAuth") ||
        !data.WriteUint64(scheduleId)) {
        return;
    }
    int rc = sa->SendRequest(3 /* FaceAuthEndCapture */, data, reply, opt);
    int32_t ret = (rc == 0) ? reply.ReadInt32() : -1;
    HILOG_WARN(LOG_CORE, "SaEndCapture scheduleId=%{public}llu ipc=%{public}d ret=%{public}d",
               (unsigned long long)scheduleId, rc, ret);
}

class BangkkFaceExecutor : public IAllInOneExecutor {
public:
    BangkkFaceExecutor()
    {
        keyPair_ = GenerateEd25519KeyPair();
        if (keyPair_ && keyPair_->pubKey && keyPair_->pubKey->buf) {
            pubKey_.assign(keyPair_->pubKey->buf,
                           keyPair_->pubKey->buf + keyPair_->pubKey->contentSize);
        } else {
            pubKey_.assign(32, 0);
        }
        LoadTemplates(templates_);
        HILOG_WARN(LOG_CORE, "BangkkFaceExecutor init pubKeyLen=%{public}zu templates=%{public}zu",
                   pubKey_.size(), templates_.size());
    }

    ~BangkkFaceExecutor() override
    {
        StopActiveWorker();
        if (keyPair_) {
            DestroyKeyPair(keyPair_);
            keyPair_ = nullptr;
        }
    }

    int32_t GetExecutorInfo(ExecutorInfo &info) override
    {
        info.sensorId = FACE_SENSOR_ID;
        info.executorMatcher = FACE_EXECUTOR_MATCHER;
        info.executorRole = OHOS::HDI::FaceAuth::V2_0::ExecutorRole::ALL_IN_ONE;
        info.authType = OHOS::HDI::FaceAuth::V2_0::AuthType::FACE;
        info.esl = ExecutorSecureLevel::ESL2;
        info.maxTemplateAcl = 3;
        info.publicKey = pubKey_;
        info.extraInfo.clear();
        HILOG_INFO(LOG_CORE, "GetExecutorInfo ok");
        return HDF_SUCCESS;
    }

    int32_t OnRegisterFinish(const std::vector<uint64_t> &templateIdList,
                             const std::vector<uint8_t> &frameworkPublicKey,
                             const std::vector<uint8_t> &extraInfo) override
    {
        (void)frameworkPublicKey;
        (void)extraInfo;
        std::lock_guard<std::mutex> lk(dbMu_);
        LoadTemplates(templates_);
        HILOG_WARN(LOG_CORE, "OnRegisterFinish fwTemplates=%{public}zu local=%{public}zu",
                   templateIdList.size(), templates_.size());
        return HDF_SUCCESS;
    }

    int32_t Cancel(uint64_t scheduleId) override
    {
        HILOG_INFO(LOG_CORE, "Cancel scheduleId=%{public}llu", (unsigned long long)scheduleId);
        cancelFlag_ = true;
        StopActiveWorker();
        return HDF_SUCCESS;
    }

    int32_t SendMessage(uint64_t scheduleId, int32_t srcRole, const std::vector<uint8_t> &msg) override
    {
        (void)scheduleId;
        (void)srcRole;
        (void)msg;
        return HDF_SUCCESS;
    }

    int32_t Enroll(uint64_t scheduleId, const std::vector<uint8_t> &extraInfo,
                   const OHOS::sptr<IExecutorCallback> &callbackObj) override
    {
        (void)extraInfo;
        if (callbackObj == nullptr) return HDF_ERR_INVALID_PARAM;
        HILOG_WARN(LOG_CORE, "Enroll scheduleId=%{public}llu", (unsigned long long)scheduleId);
        StopActiveWorker();
        cancelFlag_ = false;
        enrollProgress_ = "0";
        worker_ = std::thread(&BangkkFaceExecutor::RunEnroll, this, scheduleId, callbackObj);
        return HDF_SUCCESS;
    }

    int32_t Authenticate(uint64_t scheduleId, const std::vector<uint64_t> &templateIdList,
                         const std::vector<uint8_t> &extraInfo,
                         const OHOS::sptr<IExecutorCallback> &callbackObj) override
    {
        (void)extraInfo;
        if (callbackObj == nullptr) return HDF_ERR_INVALID_PARAM;
        HILOG_WARN(LOG_CORE, "Authenticate scheduleId=%{public}llu templates=%{public}zu",
                   (unsigned long long)scheduleId, templateIdList.size());
        StopActiveWorker();
        cancelFlag_ = false;
        worker_ = std::thread(&BangkkFaceExecutor::RunAuth, this, scheduleId, templateIdList, callbackObj);
        return HDF_SUCCESS;
    }

    int32_t Identify(uint64_t scheduleId, const std::vector<uint8_t> &extraInfo,
                     const OHOS::sptr<IExecutorCallback> &callbackObj) override
    {
        (void)scheduleId;
        (void)extraInfo;
        if (callbackObj != nullptr) {
            callbackObj->OnResult(4 /* OPERATION_NOT_SUPPORT */, {});
        }
        return HDF_SUCCESS;
    }

    int32_t Delete(const std::vector<uint64_t> &templateIdList) override
    {
        std::lock_guard<std::mutex> lk(dbMu_);
        LoadTemplates(templates_);
        for (uint64_t tid : templateIdList) {
            HILOG_WARN(LOG_CORE, "Delete templateId=%{public}llu", (unsigned long long)tid);
            templates_.erase(
                std::remove_if(templates_.begin(), templates_.end(),
                               [tid](const FaceTemplate &t) { return t.templateId == tid; }),
                templates_.end());
        }
        SaveTemplates(templates_);
        return HDF_SUCCESS;
    }

    int32_t SendCommand(int32_t commandId, const std::vector<uint8_t> &extraInfo,
                        const OHOS::sptr<IExecutorCallback> &callbackObj) override
    {
        (void)commandId;
        (void)extraInfo;
        if (callbackObj != nullptr) {
            callbackObj->OnResult(0, {});
        }
        return HDF_SUCCESS;
    }

    int32_t GetProperty(const std::vector<uint64_t> &templateIdList,
                        const std::vector<int32_t> &propertyTypes, Property &property) override
    {
        (void)templateIdList;
        (void)propertyTypes;
        property.authSubType = 0;
        property.lockoutDuration = 0;
        property.remainAttempts = remainAttempts_.load();
        {
            std::lock_guard<std::mutex> lk(propMu_);
            property.enrollmentProgress = enrollProgress_;
        }
        property.sensorInfo = "2D_RGB";
        return HDF_SUCCESS;
    }

    int32_t SetCachedTemplates(const std::vector<uint64_t> &templateIdList) override
    {
        (void)templateIdList;
        return HDF_SUCCESS;
    }

    int32_t RegisterSaCommandCallback(const OHOS::sptr<ISaCommandCallback> &callbackObj) override
    {
        std::lock_guard<std::mutex> lk(saMu_);
        saCb_ = callbackObj;
        return HDF_SUCCESS;
    }

    void SetPreviewSurface(const OHOS::sptr<OHOS::HDI::Camera::V1_0::BufferProducerSequenceable> &bp)
    {
        std::lock_guard<std::mutex> lk(previewMu_);
        if (bp != nullptr && bp->producer_ != nullptr) {
            previewSurface_ = OHOS::Surface::CreateSurfaceAsProducer(bp->producer_);
            HILOG_WARN(LOG_CORE, "SetPreviewSurface: surface=%{public}s", previewSurface_ != nullptr ? "ready" : "null");
        } else {
            previewSurface_ = nullptr;
            HILOG_WARN(LOG_CORE, "SetPreviewSurface: cleared");
        }
    }

private:
    static inline uint8_t ClampU8(int v)
    {
        return v < 0 ? 0 : (v > 255 ? 255 : static_cast<uint8_t>(v));
    }

    void RenderPreviewFrame(const sc_face_frame_hdr &hdr, const uint8_t *yPlane, const uint8_t *uvPlane)
    {
        OHOS::sptr<OHOS::Surface> surf;
        {
            std::lock_guard<std::mutex> lk(previewMu_);
            surf = previewSurface_;
        }
        if (surf == nullptr || hdr.w < 16 || hdr.h < 16 || hdr.uv_len < (hdr.w * hdr.h / 2)) {
            return;
        }
        int sw = static_cast<int>(hdr.w);
        int sh = static_cast<int>(hdr.h);
        int uw = (hdr.orientation == 270 || hdr.orientation == 90) ? sh : sw;
        int uh = (hdr.orientation == 270 || hdr.orientation == 90) ? sw : sh;

        sweetcam::PaddedRequestConfig rc = {};
        rc.c.width = uw;
        rc.c.height = uh;
        rc.c.strideAlignment = 8;
        rc.c.format = OHOS::GRAPHIC_PIXEL_FMT_RGBA_8888;
        rc.c.usage = OHOS::BUFFER_USAGE_CPU_READ | OHOS::BUFFER_USAGE_CPU_WRITE |
                     OHOS::BUFFER_USAGE_MEM_DMA | OHOS::BUFFER_USAGE_HW_TEXTURE;
        rc.c.timeout = 0;

        OHOS::sptr<OHOS::SurfaceBuffer> sb;
        int32_t fence = -1;
        OHOS::GSError ret = sweetcam::PS(surf)->ProducerSurface::RequestBuffer(sb, fence, rc.c);
        if (ret != OHOS::GSERROR_OK || sb == nullptr) {
            return;
        }
        if (fence >= 0) {
            pollfd p = { fence, POLLIN, 0 };
            poll(&p, 1, 50);
            close(fence);
        }
        OHOS::SurfaceBufferImpl *b = sweetcam::SB(sb);
        uint8_t *dst = static_cast<uint8_t *>(b->SurfaceBufferImpl::GetVirAddr());
        if (dst == nullptr) {
            b->SurfaceBufferImpl::Map();
            dst = static_cast<uint8_t *>(b->SurfaceBufferImpl::GetVirAddr());
        }
        if (dst == nullptr) {
            sweetcam::PS(surf)->ProducerSurface::CancelBuffer(sb);
            return;
        }
        int dstride = b->SurfaceBufferImpl::GetStride();
        if (dstride <= 0) dstride = uw * 4;

        for (int y = 0; y < uh; y++) {
            uint8_t *row = dst + static_cast<size_t>(y) * dstride;
            for (int x = 0; x < uw; x++) {
                int sx, sy;
                if (hdr.orientation == 270) {
                    sx = sw - 1 - y;
                    sy = sh - 1 - x;
                } else if (hdr.orientation == 90) {
                    sx = y;
                    sy = sh - 1 - x;
                } else {
                    sx = sw - 1 - x;
                    sy = y;
                }
                int Y = yPlane[static_cast<size_t>(sy) * sw + sx];
                size_t uvIdx = static_cast<size_t>(sy / 2) * sw + static_cast<size_t>(sx & ~1);
                int V = uvPlane[uvIdx];
                int U = uvPlane[uvIdx + 1];
                int C = Y - 16;
                int D = U - 128;
                int E = V - 128;
                row[x * 4 + 0] = ClampU8((298 * C + 409 * E + 128) >> 8);
                row[x * 4 + 1] = ClampU8((298 * C - 100 * D - 208 * E + 128) >> 8);
                row[x * 4 + 2] = ClampU8((298 * C + 516 * D + 128) >> 8);
                row[x * 4 + 3] = 255;
            }
        }
        b->SurfaceBufferImpl::FlushCache();
        sweetcam::PaddedFlushConfig fc = {};
        fc.c.damage.x = 0;
        fc.c.damage.y = 0;
        fc.c.damage.w = uw;
        fc.c.damage.h = uh;
        fc.c.timestamp = 0;
        (void)sweetcam::PS(surf)->ProducerSurface::FlushBuffer(sb, -1, fc.c);
    }
    void StopActiveWorker()
    {
        cancelFlag_ = true;
        int fd = activeSock_.exchange(-1);
        if (fd >= 0) {
            uint32_t cmd = SC_FACE_CMD_STOP;
            (void)send(fd, &cmd, sizeof(cmd), MSG_NOSIGNAL);
            shutdown(fd, SHUT_RDWR);
            close(fd);
        }
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    int OpenFaceFeed()
    {
        int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) return -1;
        struct timeval tv = { 0, 250000 }; /* 250ms so RecvAll honors deadlines & cancel quickly */
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        struct sockaddr_un a = {};
        a.sun_family = AF_UNIX;
        size_t nlen = strlen(SC_FACE_SOCKET_NAME);
        memcpy(a.sun_path + 1, SC_FACE_SOCKET_NAME, nlen);
        socklen_t al = static_cast<socklen_t>(offsetof(struct sockaddr_un, sun_path) + 1 + nlen);
        if (connect(fd, reinterpret_cast<struct sockaddr *>(&a), al) != 0) {
            HILOG_ERROR(LOG_CORE, "connect(@%{public}s) failed errno=%{public}d", SC_FACE_SOCKET_NAME, errno);
            close(fd);
            return -1;
        }
        uint32_t cmd = SC_FACE_CMD_START;
        if (send(fd, &cmd, sizeof(cmd), MSG_NOSIGNAL) != static_cast<ssize_t>(sizeof(cmd))) {
            HILOG_ERROR(LOG_CORE, "send(START) failed errno=%{public}d", errno);
            close(fd);
            return -1;
        }
        activeSock_.store(fd);
        HILOG_WARN(LOG_CORE, "OpenFaceFeed connected fd=%{public}d", fd);
        return fd;
    }

    void CloseFaceFeed(int fd)
    {
        if (fd < 0) return;
        int prev = activeSock_.exchange(-1);
        if (prev == fd) {
            uint32_t cmd = SC_FACE_CMD_STOP;
            (void)send(fd, &cmd, sizeof(cmd), MSG_NOSIGNAL);
            close(fd);
        }
    }

    static bool RecvAll(int fd, void *buf, size_t len, const std::atomic<bool> &cancel,
                        std::chrono::steady_clock::time_point deadline, bool &timedOut)
    {
        timedOut = false;
        uint8_t *p = static_cast<uint8_t *>(buf);
        size_t got = 0;
        while (got < len && !cancel.load()) {
            if (std::chrono::steady_clock::now() >= deadline) {
                timedOut = true;
                return false;
            }
            ssize_t r = recv(fd, p + got, len - got, 0);
            if (r > 0) {
                got += static_cast<size_t>(r);
            } else if (r < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
                continue;
            } else {
                return false;
            }
        }
        return got == len;
    }

    std::vector<uint8_t> BuildSignedResult(uint64_t scheduleId, int32_t resultCode, uint64_t templateId)
    {
        std::vector<uint8_t> out;
        Attribute *attr = GetAttributeDataBase(scheduleId, REMOTE_PIN_MSG_NONE);
        if (!attr) return out;
        /* Populate required executor result tags directly (SetResultDataInfo calls
         * DoQueryPinInfo which rejects templateId == 0 on fail/timeout/cancel!). */
        (void)SetAttributeInt32(attr, ATTR_RESULT_CODE, resultCode);
        (void)SetAttributeUint64(attr, ATTR_TEMPLATE_ID, templateId);
        (void)SetAttributeUint64(attr, ATTR_PIN_SUB_TYPE, 0);
        (void)SetAttributeInt32(attr, ATTR_REMAIN_ATTEMPTS, remainAttempts_.load());
        (void)SetAttributeInt32(attr, ATTR_LOCKOUT_DURATION, 0);
        (void)SetAttributeUint32(attr, ATTR_ACL, 3);
        Buffer *buf = CreateBufferBySize(1024);
        if (buf) {
            uint32_t sz = buf->maxSize;
            if (FormatTlvMsg(attr, keyPair_, buf->buf, &sz) == RESULT_SUCCESS) {
                out.assign(buf->buf, buf->buf + sz);
            } else {
                HILOG_ERROR(LOG_CORE, "FormatTlvMsg failed rc=%{public}d tid=%{public}llu",
                            resultCode, (unsigned long long)templateId);
            }
            DestroyBuffer(buf);
        }
        FreeAttribute(&attr);
        return out;
    }

    /* Returns 0 if face is usable + upright image & ROI filled, or a FaceTipsCode (>0) */
    static int PrepareFaceRoi(const sc_face_frame_hdr &hdr, const uint8_t *yPlane, bool strictEnroll,
                              std::vector<uint8_t> &up, int &uw, int &uh,
                              int &rx0, int &ry0, int &rx1, int &ry1)
    {
        RotateYToUpright(yPlane, static_cast<int>(hdr.w), static_cast<int>(hdr.h),
                         hdr.orientation, up, uw, uh);
        if (uw < 64 || uh < 64) return FaceTipsCode::FACE_AUTH_TIP_NOT_DETECTED;

        /* Check overall frame brightness */
        double lsum = 0.0;
        for (size_t i = 0; i < up.size(); i += 4) lsum += up[i];
        double avgLuma = lsum / (up.size() / 4.0);
        if (avgLuma < (strictEnroll ? 20.0 : 12.0)) return FaceTipsCode::FACE_AUTH_TIP_TOO_DARK;
        if (avgLuma > 245.0) return FaceTipsCode::FACE_AUTH_TIP_TOO_BRIGHT;

        int minScore = strictEnroll ? 40 : 50;
        if (hdr.n_faces > 0 && hdr.face_score >= minScore) {
            MapFaceRect(hdr, uw, uh, rx0, ry0, rx1, ry1);
            int margin = strictEnroll ? 2 : 4;
            if (rx0 < margin || rx1 > uw - margin || ry0 < margin || ry1 > uh - margin) {
                return FaceTipsCode::FACE_AUTH_TIP_NOT_DETECTED;
            }
            float fw = static_cast<float>(rx1 - rx0) / uw;
            float cx = static_cast<float>(rx0 + rx1) * 0.5f / uw;
            float cy = static_cast<float>(ry0 + ry1) * 0.5f / uh;
            float minFw = strictEnroll ? 0.20f : 0.22f;
            float maxFw = strictEnroll ? 0.90f : 0.92f;
            float minCx = strictEnroll ? 0.18f : 0.16f;
            float maxCx = strictEnroll ? 0.82f : 0.84f;
            float minCy = strictEnroll ? 0.18f : 0.14f;
            float maxCy = strictEnroll ? 0.82f : 0.86f;
            if (fw < minFw) return FaceTipsCode::FACE_AUTH_TIP_TOO_FAR;
            if (fw > maxFw) return FaceTipsCode::FACE_AUTH_TIP_TOO_CLOSE;
            if (cx < minCx) return FaceTipsCode::FACE_AUTH_TIP_TOO_LEFT;
            if (cx > maxCx) return FaceTipsCode::FACE_AUTH_TIP_TOO_RIGHT;
            if (cy < minCy) return FaceTipsCode::FACE_AUTH_TIP_TOO_HIGH;
            if (cy > maxCy) return FaceTipsCode::FACE_AUTH_TIP_TOO_LOW;
        } else {
            return FaceTipsCode::FACE_AUTH_TIP_NOT_DETECTED;
        }
        return 0;
    }

    static int AnalyzeFrame(const sc_face_frame_hdr &hdr, const uint8_t *yPlane,
                            float desc[FEAT_DIM])
    {
        std::vector<uint8_t> up;
        int uw = 0, uh = 0, rx0 = 0, ry0 = 0, rx1 = 0, ry1 = 0;
        int tip = PrepareFaceRoi(hdr, yPlane, true, up, uw, uh, rx0, ry0, rx1, ry1);
        if (tip != 0) return tip;

        float fMean = 0.0f, fStd = 0.0f;
        if (!ExtractDescriptor(up.data(), uw, uh, rx0, ry0, rx1, ry1, desc, fMean, fStd)) {
            return FaceTipsCode::FACE_AUTH_TIP_NOT_DETECTED;
        }
        if (fMean < 20.0f) return FaceTipsCode::FACE_AUTH_TIP_TOO_DARK;
        if (fMean > 240.0f) return FaceTipsCode::FACE_AUTH_TIP_TOO_BRIGHT;
        return 0;
    }

    void RunEnroll(uint64_t scheduleId, OHOS::sptr<IExecutorCallback> cb)
    {
        OHOS::sptr<FaceCaptureCallbackStub> capCb = new FaceCaptureCallbackStub();
        bool saPreview = SaBeginCapture(scheduleId, capCb);
        struct EndCaptureGuard {
            uint64_t sid;
            bool active;
            ~EndCaptureGuard()
            {
                if (active) {
                    SaEndCapture(sid);
                }
            }
        } guard { scheduleId, saPreview };

        int fd = OpenFaceFeed();
        if (fd < 0) {
            cb->OnResult(1 /* FAIL */, BuildSignedResult(scheduleId, 1, 0));
            return;
        }
        FaceTemplate tpl = {};
        auto t0 = std::chrono::steady_clock::now();
        auto deadline = t0 + std::chrono::seconds(30);
        auto lastTipTime = t0 - std::chrono::seconds(2);
        auto lastSampleTime = t0 - std::chrono::seconds(2);

        while (!cancelFlag_.load()) {
            auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                HILOG_WARN(LOG_CORE, "Enroll timed out");
                CloseFaceFeed(fd);
                cb->OnResult(3 /* TIMEOUT */, BuildSignedResult(scheduleId, 3, 0));
                return;
            }
            sc_face_frame_hdr hdr = {};
            bool to = false;
            if (!RecvAll(fd, &hdr, sizeof(hdr), cancelFlag_, deadline, to)) {
                if (to) {
                    HILOG_WARN(LOG_CORE, "Enroll timed out waiting for header");
                    CloseFaceFeed(fd);
                    cb->OnResult(3 /* TIMEOUT */, BuildSignedResult(scheduleId, 3, 0));
                    return;
                }
                break;
            }
            if (hdr.magic != SC_FACE_FRAME_MAGIC || hdr.y_len > 1024 * 1024 || hdr.uv_len > 1024 * 1024) {
                break;
            }
            std::vector<uint8_t> payload(hdr.y_len + hdr.uv_len);
            if (!RecvAll(fd, payload.data(), payload.size(), cancelFlag_, deadline, to)) {
                if (to) {
                    HILOG_WARN(LOG_CORE, "Enroll timed out waiting for payload");
                    CloseFaceFeed(fd);
                    cb->OnResult(3 /* TIMEOUT */, BuildSignedResult(scheduleId, 3, 0));
                    return;
                }
                break;
            }

            RenderPreviewFrame(hdr, payload.data(), payload.data() + hdr.y_len);

            float desc[FEAT_DIM];
            int tip = AnalyzeFrame(hdr, payload.data(), desc);
            if (tip != 0) {
                if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastTipTime).count() >= 500) {
                    cb->OnTip(tip, {});
                    lastTipTime = now;
                }
                continue;
            }

            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastSampleTime).count() < 220) {
                continue;
            }
            memcpy(tpl.samples[tpl.numSamples], desc, sizeof(desc));
            tpl.numSamples++;
            lastSampleTime = now;

            int pct = static_cast<int>((tpl.numSamples * 100) / ENROLL_SAMPLES);
            {
                std::lock_guard<std::mutex> lk(propMu_);
                enrollProgress_ = std::to_string(pct);
            }
            HILOG_WARN(LOG_CORE, "Enroll sample %{public}u/%{public}d (pct=%{public}d, frame=%{public}ux%{public}u)",
                       tpl.numSamples, ENROLL_SAMPLES, pct, hdr.w, hdr.h);
            cb->OnTip(FaceTipsCode::VENDOR_FACE_AUTH_TIP_BEGIN + 1, {});

            if (tpl.numSamples >= ENROLL_SAMPLES) {
                uint64_t tid = 0;
                {
                    std::lock_guard<std::mutex> lk(dbMu_);
                    LoadTemplates(templates_);
                    tid = NewTemplateId(templates_);
                    tpl.templateId = tid;
                    templates_.push_back(tpl);
                    SaveTemplates(templates_);
                }
                CloseFaceFeed(fd);
                auto tlv = BuildSignedResult(scheduleId, 0, tid);
                HILOG_WARN(LOG_CORE, "Enroll complete templateId=%{public}llu tlvLen=%{public}zu",
                           (unsigned long long)tid, tlv.size());
                cb->OnResult(0, tlv);
                return;
            }
        }

        CloseFaceFeed(fd);
        cb->OnResult(cancelFlag_.load() ? 2 /* CANCELED */ : 1 /* FAIL */,
                     BuildSignedResult(scheduleId, cancelFlag_.load() ? 2 : 1, 0));
    }

    void RunAuth(uint64_t scheduleId, std::vector<uint64_t> templateIdList, OHOS::sptr<IExecutorCallback> cb)
    {
        std::vector<FaceTemplate> candidates;
        {
            std::lock_guard<std::mutex> lk(dbMu_);
            LoadTemplates(templates_);
            for (const auto &t : templates_) {
                if (templateIdList.empty() ||
                    std::find(templateIdList.begin(), templateIdList.end(), t.templateId) != templateIdList.end()) {
                    candidates.push_back(t);
                }
            }
        }
        uint64_t fallbackTid = !candidates.empty() ? candidates[0].templateId : 0;
        if (candidates.empty()) {
            HILOG_WARN(LOG_CORE, "Authenticate: no matching enrolled face templates (req=%{public}zu)",
                       templateIdList.size());
            cb->OnResult(1 /* FAIL */, BuildSignedResult(scheduleId, 1, 0));
            return;
        }

        int fd = OpenFaceFeed();
        if (fd < 0) {
            cb->OnResult(1 /* FAIL */, BuildSignedResult(scheduleId, 1, fallbackTid));
            return;
        }

        auto t0 = std::chrono::steady_clock::now();
        auto deadline = t0 + std::chrono::milliseconds(6500);
        auto lastTipTime = t0 - std::chrono::seconds(2);
        int consecHits = 0;
        uint64_t hitTid = 0;
        int frameCount = 0;
        float maxSeenSim = -1.0f;
        constexpr float INSTANT_THRESHOLD = 0.78f;
        constexpr float MULTI_THRESHOLD = 0.72f;

        while (!cancelFlag_.load()) {
            auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                HILOG_WARN(LOG_CORE, "Authenticate timed out after %{public}d frames (maxSim=%{public}.3f)",
                           frameCount, maxSeenSim);
                CloseFaceFeed(fd);
                int rem = std::max(0, remainAttempts_.load() - 1);
                remainAttempts_.store(rem);
                cb->OnResult(1 /* FAIL */, BuildSignedResult(scheduleId, 1, fallbackTid));
                return;
            }
            sc_face_frame_hdr hdr = {};
            bool to = false;
            if (!RecvAll(fd, &hdr, sizeof(hdr), cancelFlag_, deadline, to)) {
                if (to) {
                    HILOG_WARN(LOG_CORE, "Authenticate timed out in RecvAll after %{public}d frames (maxSim=%{public}.3f)",
                               frameCount, maxSeenSim);
                    CloseFaceFeed(fd);
                    int rem = std::max(0, remainAttempts_.load() - 1);
                    remainAttempts_.store(rem);
                    cb->OnResult(1 /* FAIL */, BuildSignedResult(scheduleId, 1, fallbackTid));
                    return;
                }
                HILOG_WARN(LOG_CORE, "Authenticate feed EOF after %{public}d frames (cancel=%{public}d)",
                           frameCount, cancelFlag_.load() ? 1 : 0);
                break;
            }
            if (hdr.magic != SC_FACE_FRAME_MAGIC || hdr.y_len > 1024 * 1024 || hdr.uv_len > 1024 * 1024) {
                break;
            }
            std::vector<uint8_t> payload(hdr.y_len + hdr.uv_len);
            if (!RecvAll(fd, payload.data(), payload.size(), cancelFlag_, deadline, to)) {
                if (to) {
                    HILOG_WARN(LOG_CORE, "Authenticate payload timeout after %{public}d frames", frameCount);
                    CloseFaceFeed(fd);
                    cb->OnResult(1 /* FAIL */, BuildSignedResult(scheduleId, 1, fallbackTid));
                    return;
                }
                break;
            }
            frameCount++;

            std::vector<uint8_t> up;
            int uw = 0, uh = 0, rx0 = 0, ry0 = 0, rx1 = 0, ry1 = 0;
            int tip = PrepareFaceRoi(hdr, payload.data(), false, up, uw, uh, rx0, ry0, rx1, ry1);
            if (tip != 0) {
                consecHits = 0;
                if (frameCount <= 3 || (frameCount % 10) == 0) {
                    HILOG_WARN(LOG_CORE, "Auth frame#%{public}d tip=%{public}d faces=%{public}u score=%{public}u size=%{public}ux%{public}u",
                               frameCount, tip, hdr.n_faces, hdr.face_score, hdr.w, hdr.h);
                }
                if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastTipTime).count() >= 600) {
                    cb->OnTip(tip, {});
                    lastTipTime = now;
                }
                continue;
            }

            /* Evaluate center + 4 micro-shifted crops (+/-4%) to absorb ANCFD box jitter */
            int rw = rx1 - rx0;
            int rh = ry1 - ry0;
            int sx = std::max(2, rw / 25);
            int sy = std::max(2, rh / 25);
            const int shifts[5][2] = { {0, 0}, {-sx, 0}, {sx, 0}, {0, -sy}, {0, sy} };

            float bestSim = -1.0f;
            uint64_t bestTid = 0;
            bool anyDesc = false;
            for (int s = 0; s < 5; s++) {
                int x0 = std::max(0, rx0 + shifts[s][0]);
                int y0 = std::max(0, ry0 + shifts[s][1]);
                int x1 = std::min(uw, rx1 + shifts[s][0]);
                int y1 = std::min(uh, ry1 + shifts[s][1]);
                float desc[FEAT_DIM];
                float fMean = 0.0f, fStd = 0.0f;
                if (!ExtractDescriptor(up.data(), uw, uh, x0, y0, x1, y1, desc, fMean, fStd)) {
                    continue;
                }
                anyDesc = true;
                for (const auto &tpl : candidates) {
                    for (uint32_t i = 0; i < tpl.numSamples && i < ENROLL_SAMPLES; i++) {
                        float sim = CosineSim(desc, tpl.samples[i]);
                        if (sim > bestSim) {
                            bestSim = sim;
                            bestTid = tpl.templateId;
                        }
                    }
                }
            }
            if (!anyDesc) {
                consecHits = 0;
                continue;
            }
            if (bestSim > maxSeenSim) maxSeenSim = bestSim;
            HILOG_WARN(LOG_CORE, "Auth frame#%{public}d bestSim=%{public}.3f tid=%{public}llu roi=[%{public}d,%{public}d,%{public}d,%{public}d] in %{public}dx%{public}d",
                       frameCount, bestSim, (unsigned long long)bestTid, rx0, ry0, rx1, ry1, uw, uh);
            if (bestSim >= INSTANT_THRESHOLD) {
                consecHits = 2;
                hitTid = bestTid;
            } else if (bestSim >= MULTI_THRESHOLD) {
                if (bestTid == hitTid) {
                    consecHits++;
                } else {
                    hitTid = bestTid;
                    consecHits = 1;
                }
            } else {
                consecHits = 0;
            }
            if (consecHits >= 2 && hitTid != 0) {
                CloseFaceFeed(fd);
                remainAttempts_.store(5);
                auto tlv = BuildSignedResult(scheduleId, 0, hitTid);
                HILOG_WARN(LOG_CORE, "Face authenticated! tid=%{public}llu sim=%{public}.3f tlvLen=%{public}zu",
                           (unsigned long long)hitTid, bestSim, tlv.size());
                cb->OnResult(0, tlv);
                return;
            }
        }

        CloseFaceFeed(fd);
        int32_t rc = cancelFlag_.load() ? 2 /* CANCELED */ : 1 /* FAIL */;
        cb->OnResult(rc, BuildSignedResult(scheduleId, rc, fallbackTid));
    }

    KeyPair *keyPair_ = nullptr;
    std::vector<uint8_t> pubKey_;
    std::mutex dbMu_;
    std::vector<FaceTemplate> templates_;
    std::mutex propMu_;
    std::string enrollProgress_ = "0";
    std::atomic<int32_t> remainAttempts_ { 5 };
    std::mutex saMu_;
    OHOS::sptr<ISaCommandCallback> saCb_;
    std::mutex previewMu_;
    OHOS::sptr<OHOS::Surface> previewSurface_;
    std::atomic<bool> cancelFlag_ { false };
    std::atomic<int> activeSock_ { -1 };
    std::thread worker_;
};

class BangkkFaceInterface : public IFaceAuthInterface {
public:
    BangkkFaceInterface() : executor_(new BangkkFaceExecutor()) {}
    ~BangkkFaceInterface() override = default;

    int32_t GetExecutorList(std::vector<OHOS::sptr<IAllInOneExecutor>> &executorList) override
    {
        executorList.clear();
        if (executor_ != nullptr) {
            executorList.push_back(executor_);
        }
        return HDF_SUCCESS;
    }

    int32_t SetBufferProducer(const OHOS::sptr<OHOS::HDI::Camera::V1_0::BufferProducerSequenceable> &bufferProducer) override
    {
        std::lock_guard<std::mutex> lk(mu_);
        producer_ = bufferProducer;
        if (executor_ != nullptr) {
            executor_->SetPreviewSurface(bufferProducer);
        }
        HILOG_WARN(LOG_CORE, "SetBufferProducer %{public}s", bufferProducer != nullptr ? "set" : "null");
        return HDF_SUCCESS;
    }

private:
    OHOS::sptr<BangkkFaceExecutor> executor_;
    std::mutex mu_;
    OHOS::sptr<OHOS::HDI::Camera::V1_0::BufferProducerSequenceable> producer_;
};

} // namespace

extern "C" __attribute__((visibility("default")))
IFaceAuthInterface *FaceAuthInterfaceImplGetInstance(void)
{
    return new (std::nothrow) BangkkFaceInterface();
}
