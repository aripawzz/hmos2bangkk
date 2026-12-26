/*
 * sweet RIL core: entry point, reporting, worker thread, modem requests.
 * Copyright (c) 2026 hmos2sweet. Apache-2.0.
 */
#include "ril.h"

#include <cstdlib>
#include <unistd.h>

namespace sweetril {

Ril &Ril::Get()
{
    static Ril r;
    return r;
}

int SlotOf(const ReqDataInfo *req)
{
    return req ? static_cast<int>(req->slotId) : 0;
}

void Ril::Respond(int domain, const ReqDataInfo *req, int32_t err, const void *data, size_t len)
{
    if (report_ == nullptr || req == nullptr) {
        return;
    }
    struct ReportInfo ri = {};
    ri.requestInfo = const_cast<ReqDataInfo *>(req);
    ri.notifyId = 0;
    ri.type = HRIL_RESPONSE;
    ri.error = static_cast<HRilErrNumber>(err);
    int32_t slot = SlotOf(req);
    const uint8_t *d = static_cast<const uint8_t *>(data);
    switch (domain) {
        case D_CALL: report_->OnCallReport(slot, ri, d, len); break;
        case D_DATA: report_->OnDataReport(slot, ri, d, len); break;
        case D_MODEM: report_->OnModemReport(slot, ri, d, len); break;
        case D_NETWORK: report_->OnNetworkReport(slot, ri, d, len); break;
        case D_SIM: report_->OnSimReport(slot, ri, d, len); break;
        case D_SMS: report_->OnSmsReport(slot, ri, d, len); break;
        default: break;
    }
}

void Ril::Notify(int domain, int32_t slot, int32_t notifyId, const void *data, size_t len)
{
    if (report_ == nullptr) {
        return;
    }
    struct ReportInfo ri = {};
    ri.requestInfo = nullptr;
    ri.notifyId = notifyId;
    ri.type = HRIL_NOTIFICATION;
    ri.error = HRIL_ERR_SUCCESS;
    const uint8_t *d = static_cast<const uint8_t *>(data);
    switch (domain) {
        case D_CALL: report_->OnCallReport(slot, ri, d, len); break;
        case D_DATA: report_->OnDataReport(slot, ri, d, len); break;
        case D_MODEM: report_->OnModemReport(slot, ri, d, len); break;
        case D_NETWORK: report_->OnNetworkReport(slot, ri, d, len); break;
        case D_SIM: report_->OnSimReport(slot, ri, d, len); break;
        case D_SMS: report_->OnSmsReport(slot, ri, d, len); break;
        default: break;
    }
}

void Ril::Post(std::function<void()> fn)
{
    {
        std::lock_guard<std::mutex> lk(qMu_);
        queue_.push_back(std::move(fn));
    }
    qCv_.notify_one();
}

void Ril::Worker()
{
    for (;;) {
        std::function<void()> fn;
        {
            std::unique_lock<std::mutex> lk(qMu_);
            qCv_.wait(lk, [this] { return !queue_.empty(); });
            fn = std::move(queue_.front());
            queue_.erase(queue_.begin());
        }
        fn();
    }
}

void Ril::Init(const struct HRilReport *ops)
{
    report_ = ops;
    InstallSsOps(g_callOps);
    std::thread([this] { Worker(); }).detach();
    auto &w = ServiceWatcher::Get();
    for (QmiClient *c : {&dms[0], &dms[1], &nas[0], &nas[1], &uim,
                         &voice[0], &voice[1], &wms[0], &wms[1], &wds, &wda, &dsd, &dpm}) {
        w.Add(c);
    }
    for (int s = 0; s < 2; s++) {
        dms[s].OnUp([s] { ModemOnUp(s); });
        nas[s].OnUp([s] { NetworkOnUp(s); });
        voice[s].OnUp([s] { CallOnUp(s); });
        wms[s].OnUp([s] { SmsOnUp(s); });
    }
    uim.OnUp(SimOnUp);
    wda.OnUp(DataOnUp);
    ImsInit();
    w.Start();
    Klog("vendor library loaded (DSDS dual-SIM + IMS), waiting for modem QMI services");
}

/* ================================================================ MODEM */
namespace {
enum DmsOperatingMode : uint8_t {
    DMS_MODE_ONLINE = 0,
    DMS_MODE_LOW_POWER = 1,
    DMS_MODE_OFFLINE = 3,
};

void NotifyRadioState(int slot, int st)
{
    if (slot < 0 || slot > 1) return;
    Ril &r = Ril::Get();
    {
        std::lock_guard<std::mutex> lk(r.stateMu);
        r.radioState[slot] = st;
    }
    int32_t v = st;
    r.Notify(D_MODEM, slot, HNOTI_MODEM_RADIO_STATE_UPDATED, &v, sizeof(v));
}

int ReadRadioState()
{
    QmiMsg m;
    if (!Ril::Get().dms[0].Request(DMS_GET_OPERATING_MODE, m) || !m.Ok()) {
        return HRIL_RADIO_POWER_STATE_UNAVAILABLE;
    }
    uint8_t mode = DMS_MODE_LOW_POWER;
    m.GetU8(0x01, mode);
    return mode == DMS_MODE_ONLINE ? HRIL_RADIO_POWER_STATE_ON : HRIL_RADIO_POWER_STATE_OFF;
}

void ReqSetRadioState(const ReqDataInfo *req, int32_t fun, int32_t rst)
{
    int slot = ClampSlot(req);
    Ril::Get().Post([req, slot, fun, rst] {
        Ril &r = Ril::Get();
        (void)rst;
        bool wantOn = (fun == 1);
        bool anyOn = false;
        {
            std::lock_guard<std::mutex> lk(r.stateMu);
            r.radioWanted[slot] = wantOn;
            anyOn = r.radioWanted[0] || r.radioWanted[1];
        }
        uint8_t mode = anyOn ? DMS_MODE_ONLINE : DMS_MODE_LOW_POWER;
        QmiMsg m;
        bool sent = r.dms[0].Request(DMS_SET_OPERATING_MODE, TlvWriter().U8(0x01, mode), m, 30000);
        int32_t err = QmiErr(sent, m);
        /* QMI_ERR_NO_EFFECT (0x1A): already in that mode */
        if (sent && m.result != 0 && m.error == 0x1A) {
            err = HRIL_ERR_SUCCESS;
        }
        Klog("SetRadioState slot=%d fun=%d (anyOn=%d) -> mode %u, %s (err %u)",
            slot, fun, anyOn ? 1 : 0, mode, err == 0 ? "ok" : "failed", m.error);
        r.Respond(D_MODEM, req, err, nullptr, 0);
        if (err == HRIL_ERR_SUCCESS) {
            NotifyRadioState(slot, wantOn ? HRIL_RADIO_POWER_STATE_ON : HRIL_RADIO_POWER_STATE_OFF);
            if (wantOn) {
                NetworkRefresh(slot, true);
            }
        }
    });
}

void ReqGetRadioState(const ReqDataInfo *req)
{
    int slot = ClampSlot(req);
    Ril::Get().Post([req, slot] {
        Ril &r = Ril::Get();
        int32_t st;
        {
            std::lock_guard<std::mutex> lk(r.stateMu);
            st = r.radioState[slot];
        }
        if (st == HRIL_RADIO_POWER_STATE_UNAVAILABLE) {
            st = ReadRadioState();
            if (st == HRIL_RADIO_POWER_STATE_UNAVAILABLE) {
                r.Respond(D_MODEM, req, HRIL_ERR_GENERIC_FAILURE, nullptr, 0);
                return;
            }
            std::lock_guard<std::mutex> lk(r.stateMu);
            r.radioState[slot] = st;
        }
        r.Respond(D_MODEM, req, HRIL_ERR_SUCCESS, &st, sizeof(st));
    });
}

void RespondId(const ReqDataInfo *req, uint8_t tlv)
{
    int slot = ClampSlot(req);
    Ril::Get().Post([req, slot, tlv] {
        Ril &r = Ril::Get();
        QmiMsg m;
        bool sent = r.dms[slot].Request(DMS_GET_IDS, m);
        std::string s;
        if ((!sent || !m.Ok() || !m.GetStr(tlv, s) || s.empty()) && slot != 0) {
            sent = r.dms[0].Request(DMS_GET_IDS, m);
            if (sent && m.Ok()) {
                m.GetStr(tlv, s);
            }
        }
        if (!sent || !m.Ok() || s.empty()) {
            r.Respond(D_MODEM, req, sent ? HRIL_ERR_GENERIC_FAILURE : HRIL_ERR_CMD_SEND_FAILURE, nullptr, 0);
            return;
        }
        r.Respond(D_MODEM, req, HRIL_ERR_SUCCESS, s.c_str(), s.size());
    });
}

void ReqGetImei(const ReqDataInfo *req)
{
    RespondId(req, 0x11);
}

void ReqGetImeiSv(const ReqDataInfo *req)
{
    RespondId(req, 0x13);
}

void ReqGetMeid(const ReqDataInfo *req)
{
    RespondId(req, 0x12);
}

void ReqGetVoiceRadioTechnology(const ReqDataInfo *req)
{
    int slot = ClampSlot(req);
    Ril::Get().Post([req, slot] {
        HRilVoiceRadioInfo info = {};
        FillVoiceRadioInfo(slot, info);
        Ril::Get().Respond(D_MODEM, req, HRIL_ERR_SUCCESS, &info, sizeof(info));
    });
}

void ReqGetBasebandVersion(const ReqDataInfo *req)
{
    Ril::Get().Post([req] {
        QmiMsg m;
        bool sent = Ril::Get().dms[0].Request(DMS_GET_REVISION, m);
        std::string s;
        if (!sent || !m.Ok() || !m.GetStr(0x01, s)) {
            Ril::Get().Respond(D_MODEM, req, HRIL_ERR_GENERIC_FAILURE, nullptr, 0);
            return;
        }
        Ril::Get().Respond(D_MODEM, req, HRIL_ERR_SUCCESS, s.c_str(), s.size());
    });
}

void ReqShutDown(const ReqDataInfo *req)
{
    Ril::Get().Post([req] {
        QmiMsg m;
        Ril::Get().dms[0].Request(DMS_SET_OPERATING_MODE, TlvWriter().U8(0x01, DMS_MODE_LOW_POWER), m, 10000);
        Ril::Get().Respond(D_MODEM, req, HRIL_ERR_SUCCESS, nullptr, 0);
    });
}
} // namespace

void ModemOnUp(int slot)
{
    Ril &r = Ril::Get();
    /* DMS Bind Subscription (0x0054): TLV 0x01 u32: 1=PRIMARY, 2=SECONDARY */
    QmiMsg bm;
    bool bs = r.dms[slot].Request(DMS_BIND_SUBSCRIPTION,
        TlvWriter().U32(0x01, static_cast<uint32_t>(slot + 1)), bm);
    Klog("DMS%d: bind sub %d -> %s (err %u)", slot, slot + 1, bs && bm.Ok() ? "ok" : "failed", bm.error);
    int st = ReadRadioState();
    int effective = st == HRIL_RADIO_POWER_STATE_UNAVAILABLE ? HRIL_RADIO_POWER_STATE_OFF : st;
    {
        std::lock_guard<std::mutex> lk(r.stateMu);
        r.radioWanted[slot] = (effective == HRIL_RADIO_POWER_STATE_ON);
    }
    Klog("modem slot %d up, radio %s", slot, effective == HRIL_RADIO_POWER_STATE_ON ? "on" : "off");
    NotifyRadioState(slot, effective);
}

const HRilModemReq g_modemOps = {
    .SetRadioState = ReqSetRadioState,
    .GetRadioState = ReqGetRadioState,
    .GetImei = ReqGetImei,
    .GetImeiSv = ReqGetImeiSv,
    .GetMeid = ReqGetMeid,
    .GetVoiceRadioTechnology = ReqGetVoiceRadioTechnology,
    .GetBasebandVersion = ReqGetBasebandVersion,
    .ShutDown = ReqShutDown,
};

} // namespace sweetril

/* --------------------------------------------------------- entry point */
extern "C" {
static HRilOps g_ops = {
    .version = HRIL_VERSION,
    .callOps = &sweetril::g_callOps,
    .simOps = &sweetril::g_simOps,
    .smsOps = &sweetril::g_smsOps,
    .dataOps = &sweetril::g_dataOps,
    .networkOps = &sweetril::g_networkOps,
    .modemOps = &sweetril::g_modemOps,
};

__attribute__((visibility("default"))) const HRilOps *RilInitOps(const struct HRilReport *reportOps)
{
    sweetril::Ril::Get().Init(reportOps);
    return &g_ops;
}
}
