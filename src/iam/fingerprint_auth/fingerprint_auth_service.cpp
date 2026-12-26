#include <arpa/inet.h>
#include <errno.h>
#include <hdf_base.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "v2_0/fingerprint_auth_types.h"
#include "v2_0/iall_in_one_executor.h"
#include "v2_0/iexecutor_callback.h"
#include "v2_0/ifingerprint_auth_interface.h"
#include "v2_0/isa_command_callback.h"
#include "hilog/log.h"

extern "C" {
#include "adaptor_algorithm.h"
#include "attribute.h"
#include "buffer.h"
#include "executor_func_common.h"

ResultCode GetAntiBruteInfo(uint64_t t, uint32_t *c, uint64_t *s) { (void)t; if (c) *c = 0; if (s) *s = 0; return RESULT_SUCCESS; }
int32_t GetNextFailLockoutDuration(uint32_t c) { (void)c; return 0; }
ResultCode GetRemainTimes(uint64_t t, uint32_t *r, uint32_t c) { (void)t; (void)c; if (r) *r = 5; return RESULT_SUCCESS; }
ResultCode GetSubType(uint64_t t, uint64_t *s) { (void)t; if (s) *s = 0; return RESULT_SUCCESS; }
ResultCode ComputeFreezeTime(uint64_t t, uint32_t *f, uint32_t c, uint64_t s) { (void)t; (void)c; (void)s; if (f) *f = 0; return RESULT_SUCCESS; }
}

#undef LOG_DOMAIN
#undef LOG_TAG
#define LOG_DOMAIN 0xD002405
#define LOG_TAG "EGIS_FP_HDI"

using namespace OHOS::HDI::FingerprintAuth::V2_0;

namespace {

struct FpReq {
    uint32_t cmd;
    uint32_t u32_a;
    uint32_t u32_b;
    uint32_t pad;
    uint64_t u64_a;
    uint8_t  hat[69];
    char     path[128];
};

struct FpEvt {
    uint32_t type;   // 0=SYNC_REPLY, 1=ON_ENROLL_RESULT, 2=ON_ACQUIRED, 3=ON_AUTHENTICATED, 4=ON_ERROR, 5=ON_REMOVED, 6=ON_ENUMERATE
    uint32_t u32_a;
    uint32_t u32_b;
    uint32_t u32_c;
    uint64_t u64_a;
};

constexpr uint16_t SENSOR_ID = 1;
constexpr uint32_t EXECUTOR_MATCHER = 0;

class EgisExecutor : public IAllInOneExecutor {
public:
    EgisExecutor() {
        keyPair_ = GenerateEd25519KeyPair();
        if (keyPair_ && keyPair_->pubKey && keyPair_->pubKey->buf) {
            pubKey_.assign(keyPair_->pubKey->buf,
                           keyPair_->pubKey->buf + keyPair_->pubKey->contentSize);
        } else {
            pubKey_.assign(32, 0);
        }
        HILOG_INFO(LOG_CORE, "EgisExecutor init pubKeyLen=%{public}zu", pubKey_.size());
    }

    ~EgisExecutor() override {
        if (keyPair_) {
            DestroyKeyPair(keyPair_);
            keyPair_ = nullptr;
        }
    }

    int32_t GetExecutorInfo(ExecutorInfo &info) override {
        info.sensorId = SENSOR_ID;
        info.executorMatcher = EXECUTOR_MATCHER;
        info.executorRole = OHOS::HDI::FingerprintAuth::V2_0::ExecutorRole::ALL_IN_ONE;
        info.authType = OHOS::HDI::FingerprintAuth::V2_0::AuthType::FINGERPRINT;
        info.esl = ExecutorSecureLevel::ESL2;
        info.maxTemplateAcl = 3; // FINGERPRINT_CAPABILITY_LEVEL (matches PIN_CAPABILITY_LEVEL)
        info.publicKey = pubKey_;
        info.extraInfo.clear();
        HILOG_INFO(LOG_CORE, "GetExecutorInfo ok");
        return HDF_SUCCESS;
    }

    int32_t OnRegisterFinish(const std::vector<uint64_t> &templateIdList,
                             const std::vector<uint8_t> &frameworkPublicKey,
                             const std::vector<uint8_t> &extraInfo) override {
        (void)templateIdList;
        (void)frameworkPublicKey;
        (void)extraInfo;
        HILOG_INFO(LOG_CORE, "OnRegisterFinish templates=%{public}zu", templateIdList.size());
        return HDF_SUCCESS;
    }

    int32_t Cancel(uint64_t scheduleId) override {
        HILOG_INFO(LOG_CORE, "Cancel scheduleId=%{public}llu", (unsigned long long)scheduleId);
        SendIllum(SaCommandId::DISABLE_SENSOR_ILLUMINATION);
        FpReq req = {};
        req.cmd = 5; // CANCEL
        SendReq(req);
        std::lock_guard<std::mutex> lk(cbMutex_);
        if (activeCb_ != nullptr) {
            activeCb_->OnResult(2 /* CANCELED */, {});
            activeCb_ = nullptr;
        }
        return HDF_SUCCESS;
    }

    int32_t SendMessage(uint64_t scheduleId, int32_t srcRole, const std::vector<uint8_t> &msg) override {
        (void)scheduleId; (void)srcRole; (void)msg;
        return HDF_SUCCESS;
    }

    int32_t Enroll(uint64_t scheduleId, const std::vector<uint8_t> &extraInfo,
                   const OHOS::sptr<IExecutorCallback> &callbackObj) override {
        (void)extraInfo;
        if (callbackObj == nullptr) return HDF_ERR_INVALID_PARAM;
        HILOG_INFO(LOG_CORE, "Enroll scheduleId=%{public}llu", (unsigned long long)scheduleId);
        {
            std::lock_guard<std::mutex> lk(cbMutex_);
            activeCb_ = callbackObj;
            activeScheduleId_ = scheduleId;
            isEnroll_ = true;
            lastRem_ = 20;
            lastPct_ = 0;
            enrollProgress_ = "0";
        }
        SendIllum(SaCommandId::ENABLE_SENSOR_ILLUMINATION);
        FpReq pre = {};
        pre.cmd = 1; // PRE_ENROLL
        FpEvt rep = {};
        SendReq(pre, &rep);

        FpReq req = {};
        req.cmd = 2; // ENROLL
        req.u32_a = 0;  // gid
        req.u32_b = 60; // timeoutSec
        // Populate challenge, authenticator_type (PASSWORD=1), and non-zero timestamp into HAT
        memcpy(req.hat + 1, &rep.u64_a, sizeof(uint64_t));
        uint32_t authType = htonl(1);
        memcpy(req.hat + 25, &authType, sizeof(uint32_t));
        uint64_t ts = 1000;
        memcpy(req.hat + 29, &ts, sizeof(uint64_t));
        if (!SendReq(req)) {
            std::lock_guard<std::mutex> lk(cbMutex_);
            if (activeCb_) {
                activeCb_->OnResult(1, {});
                activeCb_ = nullptr;
            }
        }
        return HDF_SUCCESS;
    }

    int32_t Authenticate(uint64_t scheduleId, const std::vector<uint64_t> &templateIdList,
                         bool endAfterFirstFail, const std::vector<uint8_t> &extraInfo,
                         const OHOS::sptr<IExecutorCallback> &callbackObj) override {
        (void)templateIdList; (void)extraInfo;
        if (callbackObj == nullptr) return HDF_ERR_INVALID_PARAM;
        HILOG_INFO(LOG_CORE, "Authenticate scheduleId=%{public}llu endAfterFirstFail=%{public}d",
                   (unsigned long long)scheduleId, endAfterFirstFail ? 1 : 0);
        {
            std::lock_guard<std::mutex> lk(cbMutex_);
            activeCb_ = callbackObj;
            activeScheduleId_ = scheduleId;
            isEnroll_ = false;
            endAfterFirstFail_ = endAfterFirstFail;
            remainAttempts_ = 5;
        }
        SendIllum(SaCommandId::ENABLE_SENSOR_ILLUMINATION);
        FpReq req = {};
        req.cmd = 4; // AUTHENTICATE
        req.u64_a = scheduleId;
        req.u32_a = 0; // gid
        if (!SendReq(req)) {
            std::lock_guard<std::mutex> lk(cbMutex_);
            if (activeCb_) {
                activeCb_->OnResult(1, {});
                activeCb_ = nullptr;
            }
        }
        return HDF_SUCCESS;
    }

    int32_t Identify(uint64_t scheduleId, const std::vector<uint8_t> &extraInfo,
                     const OHOS::sptr<IExecutorCallback> &callbackObj) override {
        (void)scheduleId; (void)extraInfo;
        if (callbackObj != nullptr) callbackObj->OnResult(4 /* OPERATION_NOT_SUPPORT */, {});
        return HDF_SUCCESS;
    }

    int32_t Delete(const std::vector<uint64_t> &templateIdList) override {
        for (uint64_t tid : templateIdList) {
            HILOG_INFO(LOG_CORE, "Delete templateId=%{public}llu", (unsigned long long)tid);
            FpReq req = {};
            req.cmd = 7; // REMOVE
            req.u32_a = 0;
            req.u32_b = static_cast<uint32_t>(tid);
            SendReq(req);
        }
        return HDF_SUCCESS;
    }

    int32_t SendCommand(int32_t commandId, const std::vector<uint8_t> &extraInfo,
                        const OHOS::sptr<IExecutorCallback> &callbackObj) override {
        (void)commandId; (void)extraInfo;
        if (callbackObj != nullptr) callbackObj->OnResult(0, {});
        return HDF_SUCCESS;
    }

    int32_t GetProperty(const std::vector<uint64_t> &templateIdList,
                        const std::vector<int32_t> &propertyTypes, Property &property) override {
        (void)templateIdList; (void)propertyTypes;
        property.authSubType = 0;
        property.lockoutDuration = 0;
        {
            std::lock_guard<std::mutex> lk(cbMutex_);
            property.remainAttempts = remainAttempts_;
            property.enrollmentProgress = enrollProgress_;
        }
        property.sensorInfo =
            "{\"sensorType\":\"UNDER_SCREEN_SENSOR\","
            "\"udSensorCenterXInThousandth\":500,"
            "\"udSensorCenterYInThousandth\":899,"
            "\"udSensorRadiusInPx\":90}";
        return HDF_SUCCESS;
    }

    int32_t SetCachedTemplates(const std::vector<uint64_t> &templateIdList) override {
        (void)templateIdList;
        return HDF_SUCCESS;
    }

    int32_t RegisterSaCommandCallback(const OHOS::sptr<ISaCommandCallback> &callbackObj) override {
        std::lock_guard<std::mutex> lk(saMutex_);
        saCb_ = callbackObj;
        HILOG_INFO(LOG_CORE, "RegisterSaCommandCallback %{public}p", callbackObj.GetRefPtr());
        return HDF_SUCCESS;
    }

private:
    bool EnsureConnected() {
        if (sockFd_ >= 0) return true;
        int fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) return false;
        struct sockaddr_un addr = {};
        addr.sun_family = AF_UNIX;
        const char *name = "egisfp_bridge";
        memcpy(addr.sun_path + 1, name, 13);
        socklen_t len = 2 + 1 + 13;
        if (connect(fd, reinterpret_cast<struct sockaddr *>(&addr), len) < 0) {
            HILOG_ERROR(LOG_CORE, "connect(@egisfp_bridge) failed errno=%{public}d", errno);
            close(fd);
            return false;
        }
        sockFd_ = fd;
        HILOG_INFO(LOG_CORE, "Connected to @egisfp_bridge fd=%{public}d", fd);
        if (!rxStarted_) {
            rxStarted_ = true;
            std::thread(&EgisExecutor::RxLoop, this).detach();
        }
        return true;
    }

    bool SendReq(const FpReq &req, FpEvt *syncReply = nullptr) {
        std::lock_guard<std::mutex> lk(txMutex_);
        if (!EnsureConnected()) return false;
        if (syncReply) {
            std::lock_guard<std::mutex> rlk(replyMutex_);
            hasReply_ = false;
        }
        const uint8_t *p = reinterpret_cast<const uint8_t *>(&req);
        size_t sent = 0;
        while (sent < sizeof(req)) {
            ssize_t w = write(sockFd_, p + sent, sizeof(req) - sent);
            if (w <= 0) {
                close(sockFd_);
                sockFd_ = -1;
                return false;
            }
            sent += static_cast<size_t>(w);
        }
        if (syncReply) {
            std::unique_lock<std::mutex> rlk(replyMutex_);
            for (int i = 0; i < 200 && !hasReply_; i++) {
                rlk.unlock();
                usleep(10000);
                rlk.lock();
            }
            if (hasReply_) *syncReply = lastReply_;
        }
        return true;
    }

    void RxLoop() {
        while (true) {
            int fd = sockFd_;
            if (fd < 0) {
                usleep(100000);
                continue;
            }
            FpEvt evt = {};
            uint8_t *p = reinterpret_cast<uint8_t *>(&evt);
            size_t got = 0;
            while (got < sizeof(evt)) {
                ssize_t r = read(fd, p + got, sizeof(evt) - got);
                if (r <= 0) { got = 0; break; }
                got += static_cast<size_t>(r);
            }
            if (got < sizeof(evt)) {
                std::lock_guard<std::mutex> lk(txMutex_);
                if (sockFd_ == fd) { close(sockFd_); sockFd_ = -1; }
                continue;
            }
            if (evt.type == 0) {
                std::lock_guard<std::mutex> rlk(replyMutex_);
                lastReply_ = evt;
                hasReply_ = true;
            } else {
                HandleAsyncEvt(evt);
            }
        }
    }

    std::vector<uint8_t> BuildSignedResult(uint64_t scheduleId, int32_t resultCode, uint64_t templateId) {
        std::vector<uint8_t> out;
        Attribute *attr = GetAttributeDataBase(scheduleId, REMOTE_PIN_MSG_NONE);
        if (!attr) return out;
        SetResultDataInfo(attr, resultCode, templateId, nullptr);
        Buffer *buf = CreateBufferBySize(1024);
        if (buf) {
            uint32_t sz = buf->maxSize;
            if (FormatTlvMsg(attr, keyPair_, buf->buf, &sz) == RESULT_SUCCESS) {
                out.assign(buf->buf, buf->buf + sz);
            }
            DestroyBuffer(buf);
        }
        FreeAttribute(&attr);
        return out;
    }

    void HandleAsyncEvt(const FpEvt &evt) {
        OHOS::sptr<IExecutorCallback> cb;
        uint64_t sid = 0;
        bool isEnroll = false;
        bool endAfterFirstFail = false;
        uint32_t lastRem = 20;
        uint32_t lastPct = 0;
        {
            std::lock_guard<std::mutex> lk(cbMutex_);
            cb = activeCb_;
            sid = activeScheduleId_;
            isEnroll = isEnroll_;
            endAfterFirstFail = endAfterFirstFail_;
            lastRem = lastRem_;
            lastPct = lastPct_;
        }
        if (cb == nullptr) return;

        if (evt.type == 1) { // ON_ENROLL_RESULT
            uint32_t rem = (evt.u32_c > 20) ? 20 : evt.u32_c;
            uint32_t pct = (20 - rem) * 5;
            if (pct > 100) pct = 100;
            {
                std::lock_guard<std::mutex> lk(cbMutex_);
                lastRem_ = rem;
                lastPct_ = pct;
                enrollProgress_ = std::to_string(pct);
            }
            char json[96];
            int n = snprintf(json, sizeof(json),
                             "{\"remainingSamples\":%u,\"enrollPercentage\":%u}", rem, pct);
            std::vector<uint8_t> extra(json, json + (n > 0 ? n : 0));
            HILOG_INFO(LOG_CORE, "OnEnrollResult fid=%{public}u rem=%{public}u pct=%{public}u",
                       evt.u32_a, rem, pct);
            cb->OnTip(10005 /* FINGERPRINT_TIP_ENROLL_PROGRESS */, extra);
            if (rem == 0) {
                SendIllum(SaCommandId::DISABLE_SENSOR_ILLUMINATION);
                auto tlv = BuildSignedResult(sid, 0, evt.u32_a);
                {
                    std::lock_guard<std::mutex> lk(cbMutex_);
                    activeCb_ = nullptr;
                }
                HILOG_INFO(LOG_CORE, "Enroll complete fid=%{public}u tlvLen=%{public}zu",
                           evt.u32_a, tlv.size());
                cb->OnResult(0, tlv);
            }
        } else if (evt.type == 2) { // ON_ACQUIRED
            if (isEnroll && evt.u32_a == 0) {
                return; // ON_ENROLL_RESULT already reports good enroll progress
            }
            int32_t tip = FingerprintTipsCode::FINGERPRINT_AUTH_TIP_GOOD;
            if (evt.u32_a == 1) tip = FingerprintTipsCode::FINGERPRINT_AUTH_TIP_PARTIAL;
            else if (evt.u32_a == 2) tip = FingerprintTipsCode::FINGERPRINT_AUTH_TIP_INSUFFICIENT;
            else if (evt.u32_a == 3) tip = FingerprintTipsCode::FINGERPRINT_AUTH_TIP_DIRTY;
            else if (evt.u32_a == 4) tip = FingerprintTipsCode::FINGERPRINT_AUTH_TIP_TOO_SLOW;
            else if (evt.u32_a == 5) tip = FingerprintTipsCode::FINGERPRINT_AUTH_TIP_TOO_FAST;
            else if (evt.u32_a == 6) return; // ignore raw Egis vendor acquire codes
            char json[96];
            int n = isEnroll
                ? snprintf(json, sizeof(json),
                           "{\"remainingSamples\":%u,\"enrollPercentage\":%u}", lastRem, lastPct)
                : snprintf(json, sizeof(json), "{}");
            std::vector<uint8_t> extra(json, json + (n > 0 ? n : 0));
            cb->OnTip(tip, extra);
        } else if (evt.type == 3) { // ON_AUTHENTICATED
            HILOG_INFO(LOG_CORE, "OnAuthenticated fid=%{public}u", evt.u32_a);
            if (evt.u32_a != 0) {
                char json[128];
                int n = snprintf(json, sizeof(json),
                                 "{\"authResult\":0,\"authRemainAttempts\":5,\"lockoutDuration\":0,\"userId\":100}");
                std::vector<uint8_t> extra(json, json + (n > 0 ? n : 0));
                cb->OnTip(10001 /* FINGERPRINT_TIP_SINGLE_PROCESS */, extra);
                usleep(50000);
                SendIllum(SaCommandId::DISABLE_SENSOR_ILLUMINATION);
                auto tlv = BuildSignedResult(sid, 0, evt.u32_a);
                {
                    std::lock_guard<std::mutex> lk(cbMutex_);
                    remainAttempts_ = 5;
                    activeCb_ = nullptr;
                }
                cb->OnResult(0, tlv);
            } else {
                int remAtt = 0;
                {
                    std::lock_guard<std::mutex> lk(cbMutex_);
                    if (remainAttempts_ > 0) remainAttempts_--;
                    remAtt = remainAttempts_;
                }
                char json[128];
                int n = snprintf(json, sizeof(json),
                                 "{\"authResult\":1,\"authRemainAttempts\":%d,\"lockoutDuration\":0,\"userId\":100}",
                                 remAtt);
                std::vector<uint8_t> extra(json, json + (n > 0 ? n : 0));
                cb->OnTip(10001 /* FINGERPRINT_TIP_SINGLE_PROCESS */, extra);
                if (endAfterFirstFail || remAtt <= 0) {
                    SendIllum(SaCommandId::DISABLE_SENSOR_ILLUMINATION);
                    FpReq creq = {};
                    creq.cmd = 5; // CANCEL
                    SendReq(creq);
                    auto tlv = BuildSignedResult(sid, 1, 0);
                    {
                        std::lock_guard<std::mutex> lk(cbMutex_);
                        activeCb_ = nullptr;
                    }
                    cb->OnResult(1, tlv);
                }
            }
        } else if (evt.type == 4) { // ON_ERROR
            SendIllum(SaCommandId::DISABLE_SENSOR_ILLUMINATION);
            auto tlv = BuildSignedResult(sid, 1, 0);
            {
                std::lock_guard<std::mutex> lk(cbMutex_);
                activeCb_ = nullptr;
            }
            cb->OnResult(1, tlv);
        } else if (evt.type == 7) { // FOD_FINGER_DOWN
            if (!isEnroll) {
                const char *j = "{}";
                std::vector<uint8_t> extra(j, j + 2);
                cb->OnTip(FingerprintTipsCode::FINGERPRINT_AUTH_TIP_FINGER_DOWN, extra);
            }
        } else if (evt.type == 8) { // FOD_FINGER_UP
            if (!isEnroll) {
                const char *j = "{}";
                std::vector<uint8_t> extra(j, j + 2);
                cb->OnTip(FingerprintTipsCode::FINGERPRINT_AUTH_TIP_FINGER_UP, extra);
            }
        }
    }

    void SendIllum(SaCommandId cmdId) {
        OHOS::sptr<ISaCommandCallback> sa;
        {
            std::lock_guard<std::mutex> lk(saMutex_);
            sa = saCb_;
        }
        if (sa == nullptr) return;
        SaCommand cmd = {};
        cmd.id = cmdId;
        if (cmdId == SaCommandId::ENABLE_SENSOR_ILLUMINATION) {
            cmd.param.enableSensorIllumination = {500, 899, 90, 255, 0x00FFFFFF};
        }
        sa->OnSaCommands({cmd});
    }

    KeyPair *keyPair_ = nullptr;
    std::vector<uint8_t> pubKey_;
    int sockFd_ = -1;
    bool rxStarted_ = false;
    std::mutex txMutex_;
    std::mutex replyMutex_;
    bool hasReply_ = false;
    FpEvt lastReply_ = {};
    std::mutex cbMutex_;
    OHOS::sptr<IExecutorCallback> activeCb_;
    uint64_t activeScheduleId_ = 0;
    bool isEnroll_ = false;
    bool endAfterFirstFail_ = false;
    int remainAttempts_ = 5;
    uint32_t lastRem_ = 20;
    uint32_t lastPct_ = 0;
    std::string enrollProgress_ = "0";
    std::mutex saMutex_;
    OHOS::sptr<ISaCommandCallback> saCb_;
};

class EgisFingerprintAuthInterface : public IFingerprintAuthInterface {
public:
    EgisFingerprintAuthInterface() {
        executor_ = new EgisExecutor();
    }
    int32_t GetExecutorList(std::vector<OHOS::sptr<IAllInOneExecutor>> &executorList) override {
        if (executor_ != nullptr) executorList.push_back(executor_);
        return HDF_SUCCESS;
    }
private:
    OHOS::sptr<IAllInOneExecutor> executor_;
};

} // namespace

extern "C" IFingerprintAuthInterface *FingerprintAuthInterfaceImplGetInstance(void) {
    return new EgisFingerprintAuthInterface();
}
