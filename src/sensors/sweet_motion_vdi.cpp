/*
 * sweet_motion_vdi: Motion HDI VDI shim for Qualcomm bangkk.
 * Replaces Kirin /dev/motionhub so msdp/MotionManager connects cleanly
 * and drives auto-rotate (motionType=1002) from ADSP accel over QRTR.
 */
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <errno.h>
#include <mutex>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <time.h>
#include <unistd.h>
#include <vector>
#include <hdf_base.h>
#include <hdf_load_vdi.h>
#include <hdi_base.h>
#include <refbase.h>
#include <hilog/log.h>

#undef LOG_DOMAIN
#undef LOG_TAG
#define LOG_DOMAIN 0xD002516
#define LOG_TAG "SWEET_MOTION"

#ifndef AF_QIPCRTR
#define AF_QIPCRTR 42
#endif

namespace OHOS {
namespace HDI {
namespace Motion {
namespace V1_1 {

struct HdfMotionEventVdi {
    int32_t motion;
    int32_t result;
    int32_t status;
    int32_t datalen;
    std::vector<uint8_t> data;
};

class IMotionCallbackVdi : public HdiBase {
public:
    virtual ~IMotionCallbackVdi() = default;
    virtual int32_t OnDataEventVdi(const HdfMotionEventVdi &eventVdi) = 0;
};

class IMotionInterfaceVdi {
public:
    virtual ~IMotionInterfaceVdi() = default;
    virtual int32_t InitMotion() = 0;
    virtual int32_t EnableMotion(int32_t motionType) = 0;
    virtual int32_t DisableMotion(int32_t motionType) = 0;
    virtual int32_t RegisterMotionCallback(sptr<IMotionCallbackVdi> callbackObj) = 0;
    virtual int32_t UnregisterMotionCallback(sptr<IMotionCallbackVdi> callbackObj) = 0;
    virtual int32_t SetMotionConfig(int32_t motionType, const std::vector<uint8_t> &data) = 0;
};

namespace {
struct SockAddrQrtr {
    unsigned short family;
    uint32_t node;
    uint32_t port;
};

constexpr uint32_t SNS_CLIENT_SERVICE = 400;
constexpr uint16_t QMI_SNS_CLIENT_REQ = 0x20;
constexpr uint16_t QMI_SNS_REPORT_IND = 0x21;
constexpr uint16_t QMI_SNS_JUMBO_REPORT_IND = 0x22;
constexpr uint32_t QRTR_TYPE_NEW_SERVER = 4;
constexpr uint32_t QRTR_TYPE_NEW_LOOKUP = 10;
constexpr uint32_t QRTR_PORT_CTRL = 0xfffffffeu;

constexpr uint32_t MSG_CLIENT_DISABLE = 10;
constexpr uint32_t MSG_SUID_REQ = 512;
constexpr uint32_t MSG_SENSOR_CONFIG = 513;
constexpr uint32_t MSG_SUID_EVENT = 768;
constexpr uint32_t MSG_SENSOR_EVENT = 1025;

struct Suid {
    uint64_t lo = 0;
    uint64_t hi = 0;
    bool Valid() const { return lo || hi; }
};
const Suid LOOKUP_SUID = {0xababababababababULL, 0xababababababababULL};

struct PbOut {
    std::string b;
    void Varint(uint64_t v)
    {
        do {
            uint8_t c = v & 0x7f;
            v >>= 7;
            b.push_back(char(v ? (c | 0x80) : c));
        } while (v);
    }
    void Key(int field, int wt) { Varint((uint64_t(field) << 3) | wt); }
    void U64(int f, uint64_t v) { Key(f, 0); Varint(v); }
    void Fixed32(int f, uint32_t v) { Key(f, 5); b.append(reinterpret_cast<const char *>(&v), 4); }
    void Fixed64(int f, uint64_t v) { Key(f, 1); b.append(reinterpret_cast<const char *>(&v), 8); }
    void Float(int f, float v) { uint32_t u; memcpy(&u, &v, 4); Fixed32(f, u); }
    void Bytes(int f, const std::string &s) { Key(f, 2); Varint(s.size()); b += s; }
};

struct PbField {
    int num = 0;
    int wt = 0;
    uint64_t v = 0;
    const uint8_t *p = nullptr;
    size_t len = 0;
};

class PbIn {
public:
    PbIn(const uint8_t *p, size_t n) : p_(p), e_(p + n) {}
    bool Next(PbField &f)
    {
        if (p_ >= e_) return false;
        uint64_t key = 0;
        if (!Varint(key)) return false;
        f.num = int(key >> 3);
        f.wt = int(key & 7);
        f.v = 0;
        f.p = nullptr;
        f.len = 0;
        if (f.wt == 0) return Varint(f.v);
        if (f.wt == 1) {
            if (e_ - p_ < 8) return false;
            memcpy(&f.v, p_, 8);
            p_ += 8;
            return true;
        }
        if (f.wt == 2) {
            uint64_t n = 0;
            if (!Varint(n) || n > size_t(e_ - p_)) return false;
            f.p = p_;
            f.len = size_t(n);
            p_ += f.len;
            return true;
        }
        if (f.wt == 5) {
            if (e_ - p_ < 4) return false;
            memcpy(&f.v, p_, 4);
            p_ += 4;
            return true;
        }
        return false;
    }
private:
    bool Varint(uint64_t &out)
    {
        out = 0;
        int sh = 0;
        while (p_ < e_ && sh < 64) {
            uint8_t c = *p_++;
            out |= uint64_t(c & 0x7f) << sh;
            if (!(c & 0x80)) return true;
            sh += 7;
        }
        return false;
    }
    const uint8_t *p_, *e_;
};

std::string EncodeRequest(const Suid &suid, uint32_t msgId, const std::string &payload)
{
    PbOut su, rq, susp, o;
    su.Fixed64(1, suid.lo);
    su.Fixed64(2, suid.hi);
    if (!payload.empty()) {
        rq.Bytes(2, payload);
    }
    susp.U64(1, 1); /* client_proc_type = APSS */
    susp.U64(2, 1); /* delivery_type = NO_WAKEUP */
    o.Bytes(1, su.b);
    o.Fixed32(2, msgId);
    o.Bytes(3, susp.b);
    o.Bytes(4, rq.b);
    return o.b;
}

bool FindSnsService(uint32_t &node, uint32_t &port)
{
    int fd = socket(AF_QIPCRTR, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    SockAddrQrtr me = {};
    socklen_t sl = sizeof(me);
    if (getsockname(fd, reinterpret_cast<sockaddr *>(&me), &sl) < 0) {
        close(fd);
        return false;
    }
    uint32_t pkt[5] = {QRTR_TYPE_NEW_LOOKUP, SNS_CLIENT_SERVICE, 0, 0, 0};
    SockAddrQrtr ns = {AF_QIPCRTR, me.node, QRTR_PORT_CTRL};
    if (sendto(fd, pkt, sizeof(pkt), 0, reinterpret_cast<sockaddr *>(&ns), sizeof(ns)) < 0) {
        close(fd);
        return false;
    }
    struct timeval tv = {0, 300000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    for (int i = 0; i < 10; i++) {
        uint32_t r[8] = {};
        ssize_t n = recv(fd, r, sizeof(r), 0);
        if (n >= 20 && r[0] == QRTR_TYPE_NEW_SERVER && r[1] == SNS_CLIENT_SERVICE) {
            node = r[3];
            port = r[4];
            close(fd);
            return true;
        }
    }
    close(fd);
    return false;
}

class SnsClient {
public:
    ~SnsClient() { Close(); }
    bool Open(uint32_t node, uint32_t port)
    {
        fd_ = socket(AF_QIPCRTR, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (fd_ < 0) return false;
        struct timeval tv = {0, 300000};
        setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        node_ = node;
        port_ = port;
        return true;
    }
    void Close()
    {
        if (fd_ >= 0) close(fd_);
        fd_ = -1;
    }
    bool Send(const std::string &pb)
    {
        if (fd_ < 0 || pb.size() > 1000) return false;
        std::vector<uint8_t> m(7);
        auto tlv = [&m](uint8_t t, const void *v, uint16_t len) {
            m.push_back(t);
            m.push_back(uint8_t(len));
            m.push_back(uint8_t(len >> 8));
            const uint8_t *b = static_cast<const uint8_t *>(v);
            m.insert(m.end(), b, b + len);
        };
        std::vector<uint8_t> payload(2 + pb.size());
        payload[0] = uint8_t(pb.size());
        payload[1] = uint8_t(pb.size() >> 8);
        memcpy(payload.data() + 2, pb.data(), pb.size());
        tlv(0x01, payload.data(), uint16_t(payload.size()));
        uint8_t jumbo = 1;
        tlv(0x10, &jumbo, 1);
        uint16_t txn = ++txn_;
        uint16_t len = uint16_t(m.size() - 7);
        m[0] = 0;
        m[1] = uint8_t(txn);
        m[2] = uint8_t(txn >> 8);
        m[3] = uint8_t(QMI_SNS_CLIENT_REQ);
        m[4] = 0;
        m[5] = uint8_t(len);
        m[6] = uint8_t(len >> 8);
        SockAddrQrtr to = {AF_QIPCRTR, node_, port_};
        return sendto(fd_, m.data(), m.size(), 0, reinterpret_cast<sockaddr *>(&to), sizeof(to)) == ssize_t(m.size());
    }
    int Recv(std::vector<uint8_t> &buf, const uint8_t *&pb, size_t &pbLen)
    {
        buf.resize(16384);
        ssize_t n = recv(fd_, buf.data(), buf.size(), 0);
        if (n < 0) return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
        if (n < 7) return 0;
        uint8_t type = buf[0];
        uint16_t msg = uint16_t(buf[3] | (buf[4] << 8));
        size_t end = std::min<size_t>(size_t(n), 7u + uint16_t(buf[5] | (buf[6] << 8)));
        size_t i = 7;
        while (i + 3 <= end) {
            uint8_t t = buf[i];
            uint16_t l = uint16_t(buf[i + 1] | (buf[i + 2] << 8));
            const uint8_t *v = &buf[i + 3];
            if (i + 3 + l > end) break;
            if (type == 4 && (msg == QMI_SNS_REPORT_IND || msg == QMI_SNS_JUMBO_REPORT_IND) && t == 0x02 && l >= 2) {
                size_t pl = size_t(v[0] | (v[1] << 8));
                if (pl + 2 <= l) {
                    pb = v + 2;
                    pbLen = pl;
                    return 1;
                }
            }
            i += 3 + l;
        }
        return type == 2 ? 2 : 0;
    }
private:
    int fd_ = -1;
    uint32_t node_ = 0, port_ = 0;
    uint16_t txn_ = 0;
};

Suid LookupAccelSuid(uint32_t node, uint32_t port)
{
    SnsClient c;
    if (!c.Open(node, port)) return {};
    PbOut req;
    req.Bytes(1, "accel");
    req.U64(2, 0);
    if (!c.Send(EncodeRequest(LOOKUP_SUID, MSG_SUID_REQ, req.b))) return {};
    std::vector<uint8_t> buf;
    for (int i = 0; i < 6; i++) {
        const uint8_t *pb = nullptr;
        size_t len = 0;
        if (c.Recv(buf, pb, len) != 1) continue;
        PbIn msg(pb, len);
        PbField f;
        while (msg.Next(f)) {
            if (f.num != 2 || f.wt != 2) continue;
            PbIn ev(f.p, f.len);
            PbField g;
            uint32_t id = 0;
            const uint8_t *pl = nullptr;
            size_t pll = 0;
            while (ev.Next(g)) {
                if (g.num == 1) id = uint32_t(g.v);
                if (g.num == 3 && g.wt == 2) { pl = g.p; pll = g.len; }
            }
            if (id != MSG_SUID_EVENT || !pl) continue;
            PbIn se(pl, pll);
            PbField h;
            while (se.Next(h)) {
                if (h.num == 2 && h.wt == 2 && h.len >= 16) {
                    Suid s;
                    PbIn si(h.p, h.len);
                    PbField sf;
                    while (si.Next(sf)) {
                        if (sf.num == 1 && sf.wt == 1) s.lo = sf.v;
                        if (sf.num == 2 && sf.wt == 1) s.hi = sf.v;
                    }
                    if (s.Valid()) return s;
                }
            }
            return {};
        }
    }
    return {};
}
} // namespace

class SweetMotionVdi : public IMotionInterfaceVdi {
public:
    ~SweetMotionVdi() override { StopRot(); }

    int32_t InitMotion() override
    {
        HILOG_ERROR(LOG_CORE, "SweetMotionVdi::InitMotion ok");
        return HDF_SUCCESS;
    }

    int32_t EnableMotion(int32_t motionType) override
    {
        HILOG_ERROR(LOG_CORE, "SweetMotionVdi::EnableMotion type=%{public}d", motionType);
        uint32_t bit = (motionType == 4) ? 1u : (motionType == 1002 ? 2u : (motionType == 10 ? 4u : 0u));
        if (bit) {
            uint32_t prev = enabledMask_.fetch_or(bit);
            if (prev == 0) {
                StartRot();
            }
        }
        return HDF_SUCCESS;
    }

    int32_t DisableMotion(int32_t motionType) override
    {
        HILOG_ERROR(LOG_CORE, "SweetMotionVdi::DisableMotion type=%{public}d", motionType);
        uint32_t bit = (motionType == 4) ? 1u : (motionType == 1002 ? 2u : (motionType == 10 ? 4u : 0u));
        if (bit) {
            uint32_t now = enabledMask_.fetch_and(~bit) & ~bit;
            if (now == 0) {
                StopRot();
            }
        }
        return HDF_SUCCESS;
    }

    int32_t RegisterMotionCallback(sptr<IMotionCallbackVdi> callbackObj) override
    {
        std::lock_guard<std::mutex> lk(mu_);
        cb_ = callbackObj;
        HILOG_ERROR(LOG_CORE, "SweetMotionVdi::RegisterMotionCallback");
        return HDF_SUCCESS;
    }

    int32_t UnregisterMotionCallback(sptr<IMotionCallbackVdi> callbackObj) override
    {
        (void)callbackObj;
        std::lock_guard<std::mutex> lk(mu_);
        cb_ = nullptr;
        return HDF_SUCCESS;
    }

    int32_t SetMotionConfig(int32_t motionType, const std::vector<uint8_t> &data) override
    {
        (void)motionType;
        (void)data;
        return HDF_SUCCESS;
    }

private:
    void StartRot()
    {
        std::lock_guard<std::mutex> lk(rotMu_);
        if (rotStop_ && !*rotStop_) return;
        rotStop_ = std::make_shared<std::atomic<bool>>(false);
        auto stop = rotStop_;
        std::thread([this, stop]() { RunRot(stop); }).detach();
    }

    void StopRot()
    {
        std::lock_guard<std::mutex> lk(rotMu_);
        if (rotStop_) *rotStop_ = true;
    }

    void RunRot(std::shared_ptr<std::atomic<bool>> stop)
    {
        uint32_t node = 0, port = 0;
        Suid suid;
        bool loggedWait = false;
        while (!*stop) {
            if (FindSnsService(node, port)) {
                suid = LookupAccelSuid(node, port);
                if (suid.Valid()) break;
            }
            if (!loggedWait) {
                loggedWait = true;
                HILOG_ERROR(LOG_CORE, "SweetMotionVdi: waiting for ADSP accel SUID");
            }
            usleep(500000);
        }
        if (*stop || !suid.Valid()) return;

        SnsClient c;
        if (!c.Open(node, port)) {
            HILOG_ERROR(LOG_CORE, "SweetMotionVdi: Open failed");
            return;
        }
        PbOut cfg;
        cfg.Float(1, 25.0f);
        if (!c.Send(EncodeRequest(suid, MSG_SENSOR_CONFIG, cfg.b))) {
            HILOG_ERROR(LOG_CORE, "SweetMotionVdi: Send config failed");
            return;
        }

        int lastRot = -1;
        std::vector<uint8_t> buf;
        while (!*stop) {
            const uint8_t *pb = nullptr;
            size_t len = 0;
            if (c.Recv(buf, pb, len) != 1) continue;
            PbIn msg(pb, len);
            PbField f;
            while (msg.Next(f)) {
                if (f.num != 2 || f.wt != 2) continue;
                PbIn ev(f.p, f.len);
                PbField g;
                uint32_t id = 0;
                const uint8_t *pl = nullptr;
                size_t pll = 0;
                while (ev.Next(g)) {
                    if (g.num == 1) id = uint32_t(g.v);
                    if (g.num == 3 && g.wt == 2) { pl = g.p; pll = g.len; }
                }
                if (id != MSG_SENSOR_EVENT || !pl) continue;
                PbIn se(pl, pll);
                PbField h;
                float v[3] = {};
                int vi = 0;
                while (se.Next(h)) {
                    if (h.num != 1) continue;
                    if (h.wt == 5 && vi < 3) {
                        uint32_t u = uint32_t(h.v);
                        memcpy(&v[vi++], &u, 4);
                    } else if (h.wt == 2) {
                        for (size_t k = 0; k + 4 <= h.len && vi < 3; k += 4) {
                            memcpy(&v[vi++], h.p + k, 4);
                        }
                    }
                }
                if (vi < 3) continue;
                static bool loggedFirst = false;
                if (!loggedFirst) {
                    loggedFirst = true;
                    HILOG_ERROR(LOG_CORE, "SweetMotionVdi: first accel=(%.2f, %.2f, %.2f)", v[0], v[1], v[2]);
                }
                int rot = -1;
                if (v[1] > 6.5f && fabsf(v[0]) < 4.5f) rot = 0;
                else if (v[0] < -6.5f && fabsf(v[1]) < 4.5f) rot = 3;
                else if (v[1] < -6.5f && fabsf(v[0]) < 4.5f) rot = 2;
                else if (v[0] > 6.5f && fabsf(v[1]) < 4.5f) rot = 1;
                if (rot >= 0 && rot != lastRot) {
                    lastRot = rot;
                    HILOG_ERROR(LOG_CORE, "SweetMotionVdi: rot=%{public}d (x=%.2f y=%.2f)", rot, v[0], v[1]);
                    sptr<IMotionCallbackVdi> cb;
                    {
                        std::lock_guard<std::mutex> lk(mu_);
                        cb = cb_;
                    }
                    if (cb) {
                        uint32_t mask = enabledMask_.load();
                        if (mask & 1u) {
                            HdfMotionEventVdi evOut{4, 1, rot, 0, {}};
                            cb->OnDataEventVdi(evOut);
                        }
                        if (mask & 2u) {
                            HdfMotionEventVdi evOut{1002, 1, rot, 0, {}};
                            cb->OnDataEventVdi(evOut);
                        }
                    }
                }
                if (enabledMask_.load() & 4u) {
                    float mag = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                    if (!stepInit_) {
                        stepLp_ = mag;
                        stepInit_ = true;
                    } else {
                        stepLp_ = 0.9f * stepLp_ + 0.1f * mag;
                    }
                    float dyn = mag - stepLp_;
                    struct timespec bt {};
                    clock_gettime(CLOCK_BOOTTIME, &bt);
                    int64_t nowNs = int64_t(bt.tv_sec) * 1000000000LL + bt.tv_nsec;
                    if (!stepPeak_ && dyn > 1.8f && (nowNs - lastStepNs_) > 250000000LL) {
                        stepPeak_ = true;
                        lastStepNs_ = nowNs;
                        totalSteps_++;
                        sptr<IMotionCallbackVdi> cb;
                        {
                            std::lock_guard<std::mutex> lk(mu_);
                            cb = cb_;
                        }
                        if (cb) {
                            struct timespec rt {};
                            clock_gettime(CLOCK_REALTIME, &rt);
                            int64_t sec = rt.tv_sec;
                            int32_t words[19] = {};
                            words[2] = int32_t(sec / 100000);
                            words[3] = int32_t(sec % 100000);
                            words[5] = totalSteps_;
                            words[15] = 1;
                            words[16] = 1;
                            std::vector<uint8_t> payload(sizeof(words));
                            memcpy(payload.data(), words, sizeof(words));
                            HdfMotionEventVdi evStep{10, 1, 1, 19, payload};
                            cb->OnDataEventVdi(evStep);
                            HILOG_ERROR(LOG_CORE, "SweetMotionVdi: step total=%{public}d", totalSteps_);
                        }
                    } else if (stepPeak_ && dyn < 0.6f) {
                        stepPeak_ = false;
                    }
                }
            }
        }
        c.Send(EncodeRequest(suid, MSG_CLIENT_DISABLE, ""));
    }

    std::mutex mu_;
    sptr<IMotionCallbackVdi> cb_;
    std::mutex rotMu_;
    std::shared_ptr<std::atomic<bool>> rotStop_;
    std::atomic<uint32_t> enabledMask_{0};
    float stepLp_ = 9.81f;
    bool stepInit_ = false;
    bool stepPeak_ = false;
    int32_t totalSteps_ = 0;
    int64_t lastStepNs_ = 0;
};

struct WrapperMotionVdi {
    struct HdfVdiBase base;
    IMotionInterfaceVdi *motionModule;
};

static int32_t CreateMotionVdi(struct HdfVdiBase *vdiBase)
{
    auto *w = reinterpret_cast<WrapperMotionVdi *>(vdiBase);
    w->motionModule = new SweetMotionVdi();
    return HDF_SUCCESS;
}

static int32_t DestroyMotionVdi(struct HdfVdiBase *vdiBase)
{
    auto *w = reinterpret_cast<WrapperMotionVdi *>(vdiBase);
    delete w->motionModule;
    w->motionModule = nullptr;
    return HDF_SUCCESS;
}

static WrapperMotionVdi g_motionVdi = {
    .base = {
        .moduleVersion = 1,
        .moduleName = "motion_Service",
        .CreateVdiInstance = CreateMotionVdi,
        .DestoryVdiInstance = DestroyMotionVdi,
    },
    .motionModule = nullptr,
};

} // namespace V1_1
} // namespace Motion
} // namespace HDI
} // namespace OHOS

extern "C" __attribute__((visibility("default"))) struct HdfVdiBase *hdfVdiDesc =
    reinterpret_cast<struct HdfVdiBase *>(&OHOS::HDI::Motion::V1_1::g_motionVdi);
