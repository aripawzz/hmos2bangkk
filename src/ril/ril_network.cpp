/*
 * sweet RIL: network registration, signal, operator, selection (QMI NAS).
 * Copyright (c) 2026 hmos2sweet. Apache-2.0.
 */
#include "ril.h"

#include <cstdio>
#include <unistd.h>

namespace sweetril {
namespace {

enum : int8_t {
    RIF_CDMA_1X = 0x01,
    RIF_EVDO = 0x02,
    RIF_GSM = 0x04,
    RIF_UMTS = 0x05,
    RIF_LTE = 0x08,
    RIF_TDSCDMA = 0x09,
    RIF_NR = 0x0C,
};
enum : uint16_t {
    RAT_GSM = 1 << 2,
    RAT_UMTS = 1 << 3,
    RAT_LTE = 1 << 4,
    RAT_TDS = 1 << 5,
    RAT_NR = 1 << 6,
};

bool HasIf(const ServingInfo &s, int8_t rif)
{
    for (auto r : s.radioIfs) {
        if (r == rif) return true;
    }
    return false;
}

bool HasCap(const ServingInfo &s, uint8_t cap)
{
    for (auto c : s.dataCaps) {
        if (c == cap) return true;
    }
    return false;
}

bool ParseAsciiPlmn(const uint8_t mcc[3], const uint8_t mnc[3], uint16_t &outMcc, uint16_t &outMnc, bool &outMnc3)
{
    if (mcc[0] < '0' || mcc[0] > '9' || mcc[1] < '0' || mcc[1] > '9' || mcc[2] < '0' || mcc[2] > '9') {
        return false;
    }
    if (mnc[0] < '0' || mnc[0] > '9' || mnc[1] < '0' || mnc[1] > '9') {
        return false;
    }
    outMcc = static_cast<uint16_t>((mcc[0] - '0') * 100 + (mcc[1] - '0') * 10 + (mcc[2] - '0'));
    if (mnc[2] >= '0' && mnc[2] <= '9') {
        outMnc = static_cast<uint16_t>((mnc[0] - '0') * 100 + (mnc[1] - '0') * 10 + (mnc[2] - '0'));
        outMnc3 = true;
    } else {
        outMnc = static_cast<uint16_t>((mnc[0] - '0') * 10 + (mnc[1] - '0'));
        outMnc3 = false;
    }
    return true;
}

bool ParseSysInfo3gpp(Reader &r, ServingInfo &n, bool isLte, bool isWcdma)
{
    uint8_t domV = r.U8(), dom = r.U8();
    r.U8(); r.U8(); /* srv_capability */
    uint8_t roamV = r.U8(), roam = r.U8();
    r.U8(); r.U8(); /* is_sys_forbidden */
    uint8_t lacV = r.U8();
    uint16_t lac = r.U16();
    uint8_t cidV = r.U8();
    uint32_t cid = r.U32();
    r.U8(); r.Skip(2); /* reg_reject_info */
    uint8_t netV = r.U8();
    uint8_t mcc[3] = {}, mnc[3] = {};
    for (int i = 0; i < 3; i++) mcc[i] = r.U8();
    for (int i = 0; i < 3; i++) mnc[i] = r.U8();
    uint8_t tacV = 0;
    uint16_t tac = 0;
    uint8_t hsSrvV = 0, hsSrv = 0;
    if (isLte) {
        tacV = r.U8();
        tac = r.U16();
    } else if (isWcdma) {
        r.U8(); r.U8(); /* hs_call_status */
        hsSrvV = r.U8();
        hsSrv = r.U8();
    }
    if (!r.Ok()) {
        return false;
    }
    if (domV) {
        n.csAttach = (dom == 1 || dom == 3) ? 1 : 2;
        n.psAttach = (dom == 2 || dom == 3) ? 1 : 2;
    } else {
        n.csAttach = 1;
        n.psAttach = 1;
    }
    if (roamV) {
        /* QMI SYS_INFO roam_status: 0 = home (OFF), non-zero = roaming */
        n.roaming = (roam != 0);
    }
    if (lacV) {
        n.lac = lac;
    }
    if (cidV) {
        n.cid = cid;
    }
    if (netV) {
        ParseAsciiPlmn(mcc, mnc, n.mcc, n.mnc, n.mnc3);
    }
    if (isLte && tacV) {
        n.tac = tac;
        n.hasTac = true;
    }
    if (isWcdma && hsSrvV && hsSrv > 0) {
        n.dataCaps.push_back(hsSrv >= 4 ? 0x0C : 0x03);
    }
    return true;
}

bool ParseSysInfoNr5g(Reader &r, ServingInfo &n)
{
    uint8_t domV = r.U8(), dom = r.U8();
    r.U8(); r.U8(); /* srv_capability */
    uint8_t roamV = r.U8(), roam = r.U8();
    r.U8(); r.U8(); /* is_sys_forbidden */
    uint8_t cidV = r.U8();
    uint64_t cid = r.U64();
    uint8_t netV = r.U8();
    uint8_t mcc[3] = {}, mnc[3] = {};
    for (int i = 0; i < 3; i++) mcc[i] = r.U8();
    for (int i = 0; i < 3; i++) mnc[i] = r.U8();
    uint8_t tacV = r.U8();
    uint8_t t0 = r.U8(), t1 = r.U8(), t2 = r.U8();
    (void)t2;
    if (!r.Ok()) {
        return false;
    }
    if (domV) {
        n.csAttach = (dom == 1 || dom == 3) ? 1 : 2;
        n.psAttach = (dom == 2 || dom == 3) ? 1 : 2;
    } else {
        n.csAttach = 2;
        n.psAttach = 1;
    }
    if (roamV) {
        n.roaming = (roam != 0);
    }
    if (cidV) {
        n.cid = static_cast<uint32_t>(cid);
    }
    if (netV) {
        ParseAsciiPlmn(mcc, mnc, n.mcc, n.mnc, n.mnc3);
    }
    if (tacV) {
        n.tac = static_cast<uint16_t>(t0 | (t1 << 8));
        n.hasTac = true;
    }
    return true;
}

uint8_t SrvStatusOf(const QmiMsg &m, uint8_t tlv)
{
    uint8_t st = 0;
    if (m.Has(tlv)) {
        Reader r = m.R(tlv);
        st = r.U8();
    }
    return st;
}

/* Modern QMI NAS_GET_SYSTEM_INFO (0x004D) / NAS_SYSTEM_INFO_IND (0x004E).
 * Unlike legacy NAS_GET_SERVING_SYSTEM (0x0024), this honors NAS_BIND_SUBSCRIPTION
 * for both SUB 0 (SIM 1) and SUB 1 (SIM 2) on SM6375. */
bool ParseSystemInfo(const QmiMsg &m, ServingInfo &s)
{
    uint8_t nrSt = SrvStatusOf(m, 0x4A);
    uint8_t lteSt = SrvStatusOf(m, 0x14);
    uint8_t wcdmaSt = SrvStatusOf(m, 0x13);
    uint8_t tdsSt = SrvStatusOf(m, 0x1B);
    uint8_t gsmSt = SrvStatusOf(m, 0x12);
    if (!m.Has(0x4A) && !m.Has(0x14) && !m.Has(0x13) && !m.Has(0x1B) && !m.Has(0x12)) {
        return false;
    }
    ServingInfo n;
    n.valid = true;
    n.csAttach = 2;
    n.psAttach = 2;

    uint8_t endc = 0, dcnr = 0;
    if (m.GetU8(0x4E, endc)) n.endcAvailable = (endc != 0);
    if (m.GetU8(0x4F, dcnr)) n.dcnrRestricted = (dcnr != 0);

    if (nrSt == 2) {
        n.regState = 1;
        n.radioIfs.push_back(RIF_NR);
        if (m.Has(0x4B)) {
            Reader r = m.R(0x4B);
            ParseSysInfoNr5g(r, n);
        } else {
            n.csAttach = 1;
            n.psAttach = 1;
        }
    } else if (lteSt == 2) {
        n.regState = 1;
        n.radioIfs.push_back(RIF_LTE);
        if (m.Has(0x19)) {
            Reader r = m.R(0x19);
            ParseSysInfo3gpp(r, n, true, false);
        } else {
            n.csAttach = 1;
            n.psAttach = 1;
        }
    } else if (wcdmaSt == 2) {
        n.regState = 1;
        n.radioIfs.push_back(RIF_UMTS);
        if (m.Has(0x18)) {
            Reader r = m.R(0x18);
            ParseSysInfo3gpp(r, n, false, true);
        } else {
            n.csAttach = 1;
            n.psAttach = 1;
        }
    } else if (tdsSt == 2) {
        n.regState = 1;
        n.radioIfs.push_back(RIF_TDSCDMA);
        if (m.Has(0x1C)) {
            Reader r = m.R(0x1C);
            ParseSysInfo3gpp(r, n, false, false);
        } else {
            n.csAttach = 1;
            n.psAttach = 1;
        }
    } else if (gsmSt == 2) {
        n.regState = 1;
        n.radioIfs.push_back(RIF_GSM);
        if (m.Has(0x17)) {
            Reader r = m.R(0x17);
            ParseSysInfo3gpp(r, n, false, false);
        } else {
            n.csAttach = 1;
            n.psAttach = 1;
        }
    } else if (nrSt == 1 || nrSt == 3 || lteSt == 1 || lteSt == 3 ||
               wcdmaSt == 1 || wcdmaSt == 3 || tdsSt == 1 || tdsSt == 3 ||
               gsmSt == 1 || gsmSt == 3) {
        n.regState = 2; /* limited / searching */
    } else {
        n.regState = 0; /* not registered / power save */
    }
    s = n;
    return true;
}

bool ParseServing(const QmiMsg &m, ServingInfo &s)
{
    if (!m.Has(0x01)) {
        return false;
    }
    ServingInfo n;
    n.valid = true;
    Reader r = m.R(0x01);
    n.regState = r.U8();
    n.csAttach = r.U8();
    n.psAttach = r.U8();
    r.U8(); /* selected network */
    uint8_t cnt = r.U8();
    for (uint8_t i = 0; i < cnt && r.Ok(); i++) {
        n.radioIfs.push_back(r.S8());
    }
    uint8_t roam = 1;
    if (m.GetU8(0x10, roam)) {
        n.roaming = (roam == 0);
    }
    if (m.Has(0x11)) {
        Reader d = m.R(0x11);
        uint8_t k = d.U8();
        for (uint8_t i = 0; i < k && d.Ok(); i++) {
            n.dataCaps.push_back(d.U8());
        }
    }
    if (m.Has(0x12)) {
        Reader p = m.R(0x12);
        n.mcc = p.U16();
        n.mnc = p.U16();
        n.description = p.Str8();
    }
    m.GetU16(0x1C, n.lac);
    m.GetU32(0x1D, n.cid);
    if (m.GetU16(0x24, n.tac)) {
        n.hasTac = true;
    }
    if (m.Has(0x27)) {
        Reader p = m.R(0x27);
        uint16_t mcc = p.U16();
        uint16_t mnc = p.U16();
        uint8_t pcs = p.U8();
        if (p.Ok() && mcc == n.mcc && mnc == n.mnc) {
            n.mnc3 = pcs != 0;
        }
    }
    s = n;
    return true;
}

int32_t MapRegStatus(uint8_t regState, bool roaming)
{
    switch (regState) {
        case 1: return roaming ? REG_MT_ROAMING : REG_MT_HOME;
        case 2: return NO_REG_MT_SEARCHING;
        case 3: return REG_MT_REJECTED;
        case 4: return REG_MT_UNKNOWN;
        default: return NO_REG_MT_NO_SEARCH;
    }
}

void BuildRegInfo(int slot, const ServingInfo &s, bool cs, HRilRegMsgType msgType, HRilRegStatusInfo &ri)
{
    ri = {};
    ri.regType = cs ? CS_REG_TYPE : PS_REG_TYPE;
    ri.regMsgType = msgType;
    ri.notifyMode = REG_NOTIFY_STAT_LAC_CELLID;
    uint8_t attach = cs ? s.csAttach : s.psAttach;
    uint8_t reg = s.regState;
    /* registered, but this domain explicitly detached (e.g. LTE without CSFB) */
    if (reg == 1 && attach == 2) {
        reg = 0;
    }
    ri.regStatus = static_cast<HRilRegStatus>(MapRegStatus(reg, s.roaming));
    bool lte = HasIf(s, RIF_LTE) || HasIf(s, RIF_NR);
    ri.lacCode = (lte && s.hasTac) ? s.tac : s.lac;
    ri.cellId = static_cast<int32_t>(s.cid);
    ri.actType = static_cast<HRilRadioTech>(reg == 1 ? MapRadioTech(s) : RADIO_TECHNOLOGY_UNKNOWN);
    bool hasNrSig = false;
    {
        std::lock_guard<std::mutex> lk(Ril::Get().stateMu);
        hasNrSig = Ril::Get().signal[slot].hasNr;
    }
    ri.isNrAvailable = (HasIf(s, RIF_NR) || s.endcAvailable || hasNrSig) ? 1 : 0;
    ri.isEnDcAvailable = (HasIf(s, RIF_LTE) && (s.endcAvailable || HasIf(s, RIF_NR) || hasNrSig)) ? 1 : 0;
    ri.isDcNrRestricted = s.dcnrRestricted ? 1 : 0;
}

void ParseSignal(const QmiMsg &m, SignalInfo &g)
{
    SignalInfo n;
    if (m.Has(0x12)) {
        Reader r = m.R(0x12);
        n.gsmRssi = r.S8();
        n.hasGsm = r.Ok();
    }
    if (m.Has(0x13)) {
        Reader r = m.R(0x13);
        n.wcdmaRssi = r.S8();
        n.wcdmaEcio = r.S16();
        n.hasWcdma = r.Ok();
    }
    if (m.Has(0x19)) {
        Reader r = m.R(0x19);
        n.wcdmaRscp = r.S16();
        n.hasWcdmaRscp = r.Ok();
    }
    if (m.Has(0x14)) {
        Reader r = m.R(0x14);
        n.lteRssi = r.S8();
        n.lteRsrq = r.S8();
        n.lteRsrp = r.S16();
        n.lteSnr = r.S16();
        n.hasLte = r.Ok();
    }
    if (m.Has(0x15)) {
        Reader r = m.R(0x15);
        n.tdRscp = r.S8();
        n.hasTd = r.Ok();
    }
    if (m.Has(0x17)) {
        Reader r = m.R(0x17);
        n.nrRsrp = r.S16();
        n.nrSnr = r.S16();
        n.hasNr = (r.Ok() && n.nrRsrp != -32768 && n.nrRsrp != 0);
        if (m.Has(0x18)) {
            Reader q = m.R(0x18);
            n.nrRsrq = q.S16();
        }
    }
    g = n;
}

void BuildRssi(const SignalInfo &g, HRilRssi &r)
{
    r = {};
    if (g.hasGsm) {
        r.gsmRssi.rxlev = g.gsmRssi;
        r.gsmRssi.ber = 0;
    }
    if (g.hasWcdma) {
        r.wcdmaRssi.rxlev = g.wcdmaRssi;
        r.wcdmaRssi.ecio = -(g.wcdmaEcio / 2);
        r.wcdmaRssi.rscp = g.hasWcdmaRscp ? g.wcdmaRscp : g.wcdmaRssi;
        r.wcdmaRssi.ber = 0;
    }
    if (g.hasLte) {
        r.lteRssi.rxlev = g.lteRssi;
        r.lteRssi.rsrq = g.lteRsrq;
        r.lteRssi.rsrp = g.lteRsrp;
        r.lteRssi.snr = g.lteSnr / 10;
    }
    if (g.hasTd) {
        r.tdScdmaRssi.rscp = g.tdRscp;
    }
    if (g.hasNr) {
        r.nrRssi.rsrp = g.nrRsrp;
        r.nrRssi.rsrq = g.nrRsrq;
        r.nrRssi.sinr = g.nrSnr / 10;
    }
}

void CommitServing(int slot, ServingInfo s, bool notify, const char *src)
{
    Ril &r = Ril::Get();
    ServingInfo old;
    {
        std::lock_guard<std::mutex> lk(r.stateMu);
        old = r.serving[slot];
        if (s.regState == 1 && old.regState == 1) {
            if (s.mcc == 0 && s.mnc == 0 && old.mcc != 0) {
                s.mcc = old.mcc;
                s.mnc = old.mnc;
                s.mnc3 = old.mnc3;
            }
            if (s.description.empty() && s.mcc == old.mcc && s.mnc == old.mnc) {
                s.description = old.description;
            }
        }
        r.serving[slot] = s;
    }
    bool changed = !old.valid || old.regState != s.regState || old.csAttach != s.csAttach ||
        old.psAttach != s.psAttach || old.radioIfs != s.radioIfs || old.dataCaps != s.dataCaps ||
        old.lac != s.lac || old.cid != s.cid || old.tac != s.tac || old.roaming != s.roaming ||
        old.mcc != s.mcc || old.mnc != s.mnc;
    if (!changed || !notify) {
        return;
    }
    Log(5, "%s[slot %d]: reg %u cs %u ps %u rat %d plmn %03u-%02u '%s'", src, slot, s.regState, s.csAttach, s.psAttach,
        MapRadioTech(s), s.mcc, s.mnc, s.description.c_str());
    HRilRegStatusInfo cs, ps;
    BuildRegInfo(slot, s, true, REG_NOTIFY_TYPE, cs);
    BuildRegInfo(slot, s, false, REG_NOTIFY_TYPE, ps);
    Log(5, "reg notify[slot %d]: cs=(%d,%d) ps=(%d,%d)", slot, cs.regStatus, cs.actType, ps.regStatus, ps.actType);
    r.Notify(D_NETWORK, slot, HNOTI_NETWORK_CS_REG_STATUS_UPDATED, &cs, sizeof(cs));
    r.Notify(D_NETWORK, slot, HNOTI_NETWORK_PS_REG_STATUS_UPDATED, &ps, sizeof(ps));
    if (MapRadioTech(old) != MapRadioTech(s)) {
        HRilVoiceRadioInfo vi = {};
        FillVoiceRadioInfo(slot, vi);
        r.Notify(D_MODEM, slot, HNOTI_MODEM_VOICE_TECH_UPDATED, &vi, sizeof(vi));
    }
}

void OnSystemInfo(int slot, const QmiMsg &m, bool notify)
{
    ServingInfo s;
    if (!ParseSystemInfo(m, s)) {
        return;
    }
    CommitServing(slot, std::move(s), notify, "sysinfo");
}

void OnServing(int slot, const QmiMsg &m, bool notify)
{
    ServingInfo s;
    if (!ParseServing(m, s)) {
        return;
    }
    /* On multi-SIM SM6375, legacy NAS_SERVING_SYSTEM_IND can carry description/PLMN
     * updates; if it has a valid description for the same PLMN, merge it without
     * letting an empty/sub0 indication overwrite an active sysinfo registration. */
    Ril &r = Ril::Get();
    bool skip = false;
    {
        std::lock_guard<std::mutex> lk(r.stateMu);
        const ServingInfo &cur = r.serving[slot];
        if (cur.valid && cur.regState == 1 && s.regState != 1) {
            skip = true;
        } else if (cur.valid && cur.regState == 1 && s.regState == 1 && !s.description.empty() &&
                   (s.mcc == cur.mcc && s.mnc == cur.mnc)) {
            r.serving[slot].description = s.description;
            skip = true;
        }
    }
    if (skip) {
        return;
    }
    CommitServing(slot, std::move(s), notify, "serving");
}

void OnSignal(int slot, const QmiMsg &m)
{
    Ril &r = Ril::Get();
    SignalInfo g;
    ParseSignal(m, g);
    if (g.hasNr) {
        Log(5, "signal nr[slot %d]: rsrp=%d rsrq=%d snr=%d", slot, g.nrRsrp, g.nrRsrq, g.nrSnr);
    }
    bool wasNr = false;
    ServingInfo s;
    {
        std::lock_guard<std::mutex> lk(r.stateMu);
        wasNr = r.signal[slot].hasNr;
        r.signal[slot] = g;
        s = r.serving[slot];
    }
    HRilRssi rssi;
    BuildRssi(g, rssi);
    r.Notify(D_NETWORK, slot, HNOTI_NETWORK_SIGNAL_STRENGTH_UPDATED, &rssi, sizeof(rssi));
    if (wasNr != g.hasNr && s.valid && s.regState == 1) {
        Log(5, "nr state changed[slot %d]: %d -> %d", slot, wasNr ? 1 : 0, g.hasNr ? 1 : 0);
        HRilRegStatusInfo ps;
        BuildRegInfo(slot, s, false, REG_NOTIFY_TYPE, ps);
        r.Notify(D_NETWORK, slot, HNOTI_NETWORK_PS_REG_STATUS_UPDATED, &ps, sizeof(ps));
    }
}

void OnNetworkTime(int slot, const QmiMsg &m)
{
    if (!m.Has(0x01)) return;
    Reader r = m.R(0x01);
    uint16_t year = r.U16();
    uint8_t mon = r.U8(), day = r.U8(), hour = r.U8(), min = r.U8(), sec = r.U8();
    if (!r.Ok()) return;
    uint8_t tzU = 0;
    int tz = 0;
    if (m.GetU8(0x10, tzU)) tz = static_cast<int8_t>(tzU);
    uint8_t dst = 0;
    m.GetU8(0x11, dst);
    char buf[64];
    snprintf(buf, sizeof(buf), "%02u/%02u/%02u,%02u:%02u:%02u%c%02d,%u", year % 100, mon, day, hour, min, sec,
        tz < 0 ? '-' : '+', tz < 0 ? -tz : tz, dst);
    Klog("network time[slot %d] %s", slot, buf);
    Ril::Get().Notify(D_NETWORK, slot, HNOTI_NETWORK_TIME_UPDATED, buf, strlen(buf) + 1);
}

/* ------------------------------------------------------------ requests */
void ReqGetSignalStrength(const ReqDataInfo *req)
{
    int slot = ClampSlot(req);
    Ril::Get().Post([req, slot] {
        Ril &r = Ril::Get();
        HRilRssi rssi = {};
        QmiMsg m;
        if (r.nas[slot].Request(NAS_GET_SIGNAL_INFO, m) && m.Ok()) {
            SignalInfo g;
            ParseSignal(m, g);
            std::lock_guard<std::mutex> lk(r.stateMu);
            r.signal[slot] = g;
        }
        {
            std::lock_guard<std::mutex> lk(r.stateMu);
            BuildRssi(r.signal[slot], rssi);
        }
        r.Respond(D_NETWORK, req, HRIL_ERR_SUCCESS, &rssi, sizeof(rssi));
    });
}

void RespondReg(const ReqDataInfo *req, bool cs)
{
    int slot = ClampSlot(req);
    Ril::Get().Post([req, slot, cs] {
        Ril &r = Ril::Get();
        ServingInfo s;
        QmiMsg m;
        if (r.nas[slot].Request(NAS_GET_SYSTEM_INFO, m) && m.Ok()) {
            OnSystemInfo(slot, m, false);
        } else if (r.nas[slot].Request(NAS_GET_SERVING_SYSTEM, m) && m.Ok()) {
            OnServing(slot, m, false);
        }
        {
            std::lock_guard<std::mutex> lk(r.stateMu);
            s = r.serving[slot];
        }
        HRilRegStatusInfo ri;
        BuildRegInfo(slot, s, cs, REG_RESPONSE_TYPE, ri);
        r.Respond(D_NETWORK, req, HRIL_ERR_SUCCESS, &ri, sizeof(ri));
    });
}

void ReqGetCsRegStatus(const ReqDataInfo *req)
{
    RespondReg(req, true);
}

void ReqGetPsRegStatus(const ReqDataInfo *req)
{
    RespondReg(req, false);
}

bool IsNumeric(const std::string &s)
{
    if (s.empty()) return true;
    for (char c : s) {
        if ((c < '0' || c > '9') && c != ' ' && c != '-') return false;
    }
    return true;
}

std::string DecodeName(uint8_t enc, const std::vector<uint8_t> &b)
{
    std::string s;
    if (enc == 0x04) { /* UCS2, little endian from the modem */
        for (size_t i = 0; i + 1 < b.size(); i += 2) {
            uint16_t c = static_cast<uint16_t>(b[i] | b[i + 1] << 8);
            if (c < 0x80) {
                s.push_back(static_cast<char>(c));
            } else if (c < 0x800) {
                s.push_back(static_cast<char>(0xC0 | c >> 6));
                s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            } else {
                s.push_back(static_cast<char>(0xE0 | c >> 12));
                s.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
                s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            }
        }
    } else {
        for (uint8_t c : b) {
            if (c >= 0x20 && c < 0x7F) s.push_back(static_cast<char>(c));
        }
    }
    return s;
}

void ReqGetOperatorInfo(const ReqDataInfo *req)
{
    int slot = ClampSlot(req);
    Ril::Get().Post([req, slot] {
        Ril &r = Ril::Get();
        ServingInfo s;
        {
            QmiMsg m;
            if (r.nas[slot].Request(NAS_GET_SYSTEM_INFO, m) && m.Ok()) {
                OnSystemInfo(slot, m, false);
            } else if (r.nas[slot].Request(NAS_GET_SERVING_SYSTEM, m) && m.Ok()) {
                OnServing(slot, m, false);
            }
            std::lock_guard<std::mutex> lk(r.stateMu);
            s = r.serving[slot];
        }
        if (!s.valid || s.regState != 1 || s.mcc == 0) {
            const char *empty[3] = {"", "", ""};
            r.Respond(D_NETWORK, req, HRIL_ERR_SUCCESS, empty, sizeof(empty));
            return;
        }
        std::string numeric = PlmnNumeric(s);
        std::string longName = s.description, shortName;
        {
            TlvWriter w;
            uint8_t plmn[4] = {static_cast<uint8_t>(s.mcc), static_cast<uint8_t>(s.mcc >> 8),
                static_cast<uint8_t>(s.mnc), static_cast<uint8_t>(s.mnc >> 8)};
            w.Raw(0x01, plmn, 4);
            w.U8(0x11, s.mnc3 ? 1 : 0);
            QmiMsg m;
            if (r.nas[slot].Request(NAS_GET_PLMN_NAME, w, m, 5000) && m.Ok() && m.Has(0x10)) {
                Reader p = m.R(0x10);
                p.U8();
                p.Bytes(p.U8()); /* SPN */
                uint8_t senc = p.U8();
                p.U8();
                p.U8();
                std::vector<uint8_t> sn = p.Bytes(p.U8());
                uint8_t lenc = p.U8();
                p.U8();
                p.U8();
                std::vector<uint8_t> ln = p.Bytes(p.U8());
                if (p.Ok()) {
                    std::string l = DecodeName(lenc, ln), sh = DecodeName(senc, sn);
                    if (!l.empty()) longName = l;
                    if (!sh.empty()) shortName = sh;
                }
            }
        }
        if (IsNumeric(longName)) longName = numeric;
        if (shortName.empty()) shortName = longName;
        const char *resp[3] = {longName.c_str(), shortName.c_str(), numeric.c_str()};
        r.Respond(D_NETWORK, req, HRIL_ERR_SUCCESS, resp, sizeof(resp));
    });
}

void ReqGetNetworkSearchInformation(const ReqDataInfo *req)
{
    int slot = ClampSlot(req);
    /* a scan takes a minute or two: keep it off the request worker */
    std::thread([req, slot] {
        Ril &r = Ril::Get();
        QmiMsg m;
        bool sent = r.nas[slot].Request(NAS_NETWORK_SCAN, TlvWriter().U8(0x10, 0x07 /* GSM|UMTS|LTE */), m, 240000);
        if (!sent || !m.Ok() || !m.Has(0x10)) {
            r.Respond(D_NETWORK, req, HRIL_ERR_NETWORK_SEARCH_TIMEOUT, nullptr, 0);
            return;
        }
        struct Net {
            uint16_t mcc, mnc;
            uint8_t status;
            std::string desc, numeric;
            int rat = RADIO_TECHNOLOGY_UNKNOWN;
        };
        std::vector<Net> nets;
        Reader p = m.R(0x10);
        uint16_t n = p.U16();
        for (uint16_t i = 0; i < n && p.Ok(); i++) {
            Net x;
            x.mcc = p.U16();
            x.mnc = p.U16();
            x.status = p.U8();
            x.desc = p.Str8();
            nets.push_back(x);
        }
        if (m.Has(0x11)) {
            Reader q = m.R(0x11);
            uint16_t k = q.U16();
            for (uint16_t i = 0; i < k && q.Ok(); i++) {
                uint16_t mcc = q.U16(), mnc = q.U16();
                int8_t rif = q.S8();
                if (i < nets.size() && nets[i].mcc == mcc && nets[i].mnc == mnc) {
                    nets[i].rat = rif == RIF_LTE ? RADIO_TECHNOLOGY_LTE :
                        rif == RIF_UMTS ? RADIO_TECHNOLOGY_WCDMA :
                        rif == RIF_GSM ? RADIO_TECHNOLOGY_GSM : RADIO_TECHNOLOGY_UNKNOWN;
                }
            }
        }
        std::vector<bool> three(nets.size(), false);
        if (m.Has(0x12)) {
            Reader q = m.R(0x12);
            uint16_t k = q.U16();
            for (uint16_t i = 0; i < k && q.Ok(); i++) {
                q.U16();
                q.U16();
                uint8_t pcs = q.U8();
                if (i < three.size()) three[i] = pcs != 0;
            }
        }
        std::vector<AvailableOperInfo> infos(nets.size());
        std::vector<AvailableOperInfo *> ptrs;
        for (size_t i = 0; i < nets.size(); i++) {
            char buf[16];
            snprintf(buf, sizeof(buf), three[i] ? "%03u%03u" : "%03u%02u", nets[i].mcc, nets[i].mnc);
            nets[i].numeric = buf;
            if (nets[i].desc.empty()) nets[i].desc = nets[i].numeric;
            uint8_t st = nets[i].status;
            int status = (st & 0x01) ? 2 : (st & 0x10) ? 3 : (st & 0x02) ? 1 : 0;
            infos[i].longName = const_cast<char *>(nets[i].desc.c_str());
            infos[i].shortName = const_cast<char *>(nets[i].desc.c_str());
            infos[i].numeric = const_cast<char *>(nets[i].numeric.c_str());
            infos[i].status = status;
            infos[i].rat = nets[i].rat;
            ptrs.push_back(&infos[i]);
        }
        r.Respond(D_NETWORK, req, HRIL_ERR_SUCCESS, ptrs.data(), ptrs.size() * sizeof(AvailableOperInfo *));
    }).detach();
}

void ReqGetNetworkSelectionMode(const ReqDataInfo *req)
{
    int slot = ClampSlot(req);
    Ril::Get().Post([req, slot] {
        QmiMsg m;
        bool sent = Ril::Get().nas[slot].Request(NAS_GET_SYSTEM_SELECTION_PREFERENCE, m);
        uint8_t mode = 0;
        if (sent && m.Ok()) {
            m.GetU8(0x16, mode);
        }
        int32_t v = mode;
        Ril::Get().Respond(D_NETWORK, req, sent ? HRIL_ERR_SUCCESS : HRIL_ERR_CMD_SEND_FAILURE, &v, sizeof(v));
    });
}

void ReqSetNetworkSelectionMode(const ReqDataInfo *req, const HRilSetNetworkModeInfo *data)
{
    int slot = ClampSlot(req);
    int32_t mode = data ? data->selectMode : 0;
    std::string oper = (data && data->oper) ? data->oper : "";
    Ril::Get().Post([req, slot, mode, oper] {
        TlvWriter w;
        uint16_t mcc = 0, mnc = 0;
        bool three = false;
        if (mode == 1 && oper.size() >= 5) {
            mcc = static_cast<uint16_t>(atoi(oper.substr(0, 3).c_str()));
            mnc = static_cast<uint16_t>(atoi(oper.substr(3).c_str()));
            three = oper.size() >= 6;
        }
        uint8_t sel[5] = {static_cast<uint8_t>(mode == 1 ? 1 : 0), static_cast<uint8_t>(mcc),
            static_cast<uint8_t>(mcc >> 8), static_cast<uint8_t>(mnc), static_cast<uint8_t>(mnc >> 8)};
        w.Raw(0x16, sel, 5);
        w.U8(0x17, 0); /* permanent */
        if (mode == 1) {
            w.U8(0x1A, three ? 1 : 0);
        }
        QmiMsg m;
        bool sent = Ril::Get().nas[slot].Request(NAS_SET_SYSTEM_SELECTION_PREFERENCE, w, m, 30000);
        Ril::Get().Respond(D_NETWORK, req, QmiErr(sent, m), nullptr, 0);
    });
}

uint16_t PrefToMask(int32_t t)
{
    switch (t) {
        case HRIL_NETWORK_GSM: return RAT_GSM;
        case HRIL_NETWORK_WCDMA: return RAT_UMTS;
        case HRIL_NETWORK_LTE: return RAT_LTE;
        case HRIL_NETWORK_LTE_WCDMA: return RAT_LTE | RAT_UMTS;
        case HRIL_NETWORK_LTE_WCDMA_GSM: return RAT_LTE | RAT_UMTS | RAT_GSM;
        case HRIL_NETWORK_WCDMA_GSM: return RAT_UMTS | RAT_GSM;
        case HRIL_NETWORK_TDSCDMA: return RAT_TDS;
        case HRIL_NETWORK_TDSCDMA_GSM: return RAT_TDS | RAT_GSM;
        case HRIL_NETWORK_TDSCDMA_WCDMA_GSM: return RAT_TDS | RAT_UMTS | RAT_GSM;
        case HRIL_NETWORK_LTE_TDSCDMA_WCDMA_GSM: return RAT_LTE | RAT_TDS | RAT_UMTS | RAT_GSM;
        case HRIL_NETWORK_NR: return RAT_NR;
        case HRIL_NETWORK_NR_LTE: return RAT_NR | RAT_LTE;
        case HRIL_NETWORK_NR_LTE_WCDMA: return RAT_NR | RAT_LTE | RAT_UMTS;
        case HRIL_NETWORK_NR_LTE_WCDMA_GSM:
        case HRIL_NETWORK_NR_LTE_WCDMA_GSM_EVDO_CDMA: return RAT_NR | RAT_LTE | RAT_UMTS | RAT_GSM;
        case HRIL_NETWORK_NR_LTE_EVDO_CDMA: return RAT_NR | RAT_LTE;
        case HRIL_NETWORK_NR_LTE_TDSCDMA: return RAT_NR | RAT_LTE | RAT_TDS;
        case HRIL_NETWORK_NR_LTE_TDSCDMA_GSM: return RAT_NR | RAT_LTE | RAT_TDS | RAT_GSM;
        case HRIL_NETWORK_NR_LTE_TDSCDMA_WCDMA: return RAT_NR | RAT_LTE | RAT_TDS | RAT_UMTS;
        case HRIL_NETWORK_NR_LTE_TDSCDMA_WCDMA_GSM:
        case HRIL_NETWORK_NR_LTE_TDSCDMA_WCDMA_GSM_EVDO_CDMA:
            return RAT_NR | RAT_LTE | RAT_TDS | RAT_UMTS | RAT_GSM;
        default: return RAT_NR | RAT_LTE | RAT_UMTS | RAT_GSM;
    }
}

int32_t MaskToPref(uint16_t m)
{
    m &= (RAT_GSM | RAT_UMTS | RAT_LTE | RAT_TDS | RAT_NR);
    if (m & RAT_NR) {
        if (m == RAT_NR) return HRIL_NETWORK_NR;
        if (m == (RAT_NR | RAT_LTE)) return HRIL_NETWORK_NR_LTE;
        if (m == (RAT_NR | RAT_LTE | RAT_UMTS)) return HRIL_NETWORK_NR_LTE_WCDMA;
        if (m == (RAT_NR | RAT_LTE | RAT_UMTS | RAT_GSM)) return HRIL_NETWORK_NR_LTE_WCDMA_GSM;
        if (m == (RAT_NR | RAT_LTE | RAT_TDS | RAT_UMTS | RAT_GSM)) return HRIL_NETWORK_NR_LTE_TDSCDMA_WCDMA_GSM;
        return HRIL_NETWORK_NR_LTE_WCDMA_GSM;
    }
    if (m == RAT_GSM) return HRIL_NETWORK_GSM;
    if (m == RAT_UMTS) return HRIL_NETWORK_WCDMA;
    if (m == RAT_LTE) return HRIL_NETWORK_LTE;
    if (m == (RAT_LTE | RAT_UMTS)) return HRIL_NETWORK_LTE_WCDMA;
    if (m == (RAT_UMTS | RAT_GSM)) return HRIL_NETWORK_WCDMA_GSM;
    if (m == (RAT_TDS | RAT_UMTS | RAT_GSM)) return HRIL_NETWORK_TDSCDMA_WCDMA_GSM;
    if (m == (RAT_LTE | RAT_TDS | RAT_UMTS | RAT_GSM)) return HRIL_NETWORK_LTE_TDSCDMA_WCDMA_GSM;
    return HRIL_NETWORK_LTE_WCDMA_GSM;
}

void ReqGetPreferredNetwork(const ReqDataInfo *req)
{
    int slot = ClampSlot(req);
    Ril::Get().Post([req, slot] {
        QmiMsg m;
        bool sent = Ril::Get().nas[slot].Request(NAS_GET_SYSTEM_SELECTION_PREFERENCE, m);
        uint16_t mask = RAT_LTE | RAT_UMTS | RAT_GSM;
        if (sent && m.Ok()) {
            m.GetU16(0x11, mask);
        }
        int32_t v = MaskToPref(mask);
        Log(5, "GetPreferredNetwork[slot %d]: sent=%d ok=%d mask=0x%04x -> %d", slot, sent ? 1 : 0, m.Ok() ? 1 : 0, mask, v);
        Ril::Get().Respond(D_NETWORK, req, sent ? HRIL_ERR_SUCCESS : HRIL_ERR_CMD_SEND_FAILURE, &v, sizeof(v));
    });
}

void ReqSetPreferredNetwork(const ReqDataInfo *req, const int32_t *data)
{
    int slot = ClampSlot(req);
    int32_t t = data ? *data : HRIL_NETWORK_LTE_WCDMA_GSM;
    Ril::Get().Post([req, slot, t] {
        TlvWriter w;
        w.U16(0x11, PrefToMask(t));
        w.U8(0x17, 0);
        QmiMsg m;
        bool sent = Ril::Get().nas[slot].Request(NAS_SET_SYSTEM_SELECTION_PREFERENCE, w, m, 30000);
        Ril::Get().Respond(D_NETWORK, req, QmiErr(sent, m), nullptr, 0);
    });
}

void ReqGetNeighboringCellInfoList(const ReqDataInfo *req)
{
    CellInfoList l = {0, nullptr};
    Ril::Get().Respond(D_NETWORK, req, HRIL_ERR_SUCCESS, &l, sizeof(l));
}

void ReqGetCurrentCellInfo(const ReqDataInfo *req)
{
    int slot = ClampSlot(req);
    Ril::Get().Post([req, slot] {
        Ril &r = Ril::Get();
        ServingInfo s;
        SignalInfo g;
        {
            std::lock_guard<std::mutex> lk(r.stateMu);
            s = r.serving[slot];
            g = r.signal[slot];
        }
        CurrentCellInfoVendor cell = {};
        CurrentCellInfoList list = {0, &cell};
        if (s.valid && s.regState == 1) {
            cell.mcc = s.mcc;
            cell.mnc = s.mnc;
            int tech = MapRadioTech(s);
            if (tech == RADIO_TECHNOLOGY_LTE || tech == RADIO_TECHNOLOGY_LTE_CA || tech == RADIO_TECHNOLOGY_NR) {
                cell.ratType = NETWORK_TYPE_LTE;
                cell.ServiceCellParas.lte.cellId = static_cast<int32_t>(s.cid);
                cell.ServiceCellParas.lte.tac = s.tac;
                cell.ServiceCellParas.lte.rsrp = g.lteRsrp;
                cell.ServiceCellParas.lte.rsrq = g.lteRsrq;
                cell.ServiceCellParas.lte.rssi = g.lteRssi;
            } else if (tech == RADIO_TECHNOLOGY_GSM) {
                cell.ratType = NETWORK_TYPE_GSM;
                cell.ServiceCellParas.gsm.cellId = static_cast<int32_t>(s.cid);
                cell.ServiceCellParas.gsm.lac = s.lac;
                cell.ServiceCellParas.gsm.rxlev = g.gsmRssi;
            } else if (tech == RADIO_TECHNOLOGY_TD_SCDMA) {
                cell.ratType = NETWORK_TYPE_TDSCDMA;
                cell.ServiceCellParas.tdscdma.cellId = static_cast<int32_t>(s.cid);
                cell.ServiceCellParas.tdscdma.lac = s.lac;
                cell.ServiceCellParas.tdscdma.rscp = g.tdRscp;
            } else {
                cell.ratType = NETWORK_TYPE_WCDMA;
                cell.ServiceCellParas.wcdma.cellId = static_cast<int32_t>(s.cid);
                cell.ServiceCellParas.wcdma.lac = s.lac;
                cell.ServiceCellParas.wcdma.rscp = g.hasWcdmaRscp ? g.wcdmaRscp : g.wcdmaRssi;
                cell.ServiceCellParas.wcdma.rxlev = g.wcdmaRssi;
                cell.ServiceCellParas.wcdma.ecno = -(g.wcdmaEcio / 2);
            }
            list.itemNum = 1;
        }
        r.Respond(D_NETWORK, req, HRIL_ERR_SUCCESS, &list, sizeof(list));
    });
}

void ReqGetPhysicalChannelConfig(const ReqDataInfo *req)
{
    HRilChannelConfigList l = {0, nullptr};
    Ril::Get().Respond(D_NETWORK, req, HRIL_ERR_SUCCESS, &l, sizeof(l));
}

void ReqOk(const ReqDataInfo *req)
{
    Ril::Get().Respond(D_NETWORK, req, HRIL_ERR_SUCCESS, nullptr, 0);
}

void ReqSetLocateUpdates(const ReqDataInfo *req, HRilRegNotifyMode)
{
    ReqOk(req);
}

void ReqSetNotificationFilter(const ReqDataInfo *req, const int32_t *)
{
    ReqOk(req);
}

void ReqSetDeviceState(const ReqDataInfo *req, const int32_t *, const int32_t *)
{
    ReqOk(req);
}

void ReqRespondInt(const ReqDataInfo *req, int32_t v)
{
    Ril::Get().Respond(D_NETWORK, req, HRIL_ERR_SUCCESS, &v, sizeof(v));
}

void ReqGetRrcConnectionState(const ReqDataInfo *req)
{
    ReqRespondInt(req, 0);
}

void ReqSetNrOptionMode(const ReqDataInfo *req, const int32_t *)
{
    ReqOk(req);
}

void ReqGetNrOptionMode(const ReqDataInfo *req)
{
    /* 3 = NR_OPTION_NSA_AND_SA */
    ReqRespondInt(req, 3);
}

void ReqGetImsRegStatus(const ReqDataInfo *req)
{
    int slot = ClampSlot(req);
    HRilImsRegStatusInfo i = {};
    ImsFillRegStatus(slot, REG_RESPONSE_TYPE, i);
    Ril::Get().Respond(D_NETWORK, req, HRIL_ERR_SUCCESS, &i, sizeof(i));
}
} // namespace

int MapRadioTech(const ServingInfo &s)
{
    if (HasIf(s, RIF_NR)) return RADIO_TECHNOLOGY_NR;
    if (HasIf(s, RIF_LTE)) return RADIO_TECHNOLOGY_LTE;
    if (HasIf(s, RIF_UMTS)) {
        if (HasCap(s, 0x0D) || HasCap(s, 0x0C)) return RADIO_TECHNOLOGY_HSPAP;
        if (HasCap(s, 0x03) || HasCap(s, 0x04)) return RADIO_TECHNOLOGY_HSPA;
        return RADIO_TECHNOLOGY_WCDMA;
    }
    if (HasIf(s, RIF_TDSCDMA)) return RADIO_TECHNOLOGY_TD_SCDMA;
    if (HasIf(s, RIF_GSM)) return RADIO_TECHNOLOGY_GSM;
    if (HasIf(s, RIF_EVDO)) return RADIO_TECHNOLOGY_EVDO;
    if (HasIf(s, RIF_CDMA_1X)) return RADIO_TECHNOLOGY_1XRTT;
    return RADIO_TECHNOLOGY_UNKNOWN;
}

std::string PlmnNumeric(const ServingInfo &s)
{
    char buf[16];
    snprintf(buf, sizeof(buf), s.mnc3 || s.mnc > 99 ? "%03u%03u" : "%03u%02u", s.mcc, s.mnc);
    return buf;
}

void FillVoiceRadioInfo(int slot, HRilVoiceRadioInfo &info)
{
    static const char *const sysNames[] = {"NO SERVICE", "GSM", "CDMA", "WCDMA", "TD-SCDMA", "WIMAX", "LTE",
        "LTE-CA", "NR"};
    Ril &r = Ril::Get();
    ServingInfo s;
    bool simReady;
    {
        std::lock_guard<std::mutex> lk(r.stateMu);
        s = r.serving[slot];
        simReady = r.cards[slot].cardState == 1 && r.cards[slot].appState == 7;
    }
    info = {};
    bool reg = s.valid && s.regState == 1;
    info.srvStatus = reg ? HRIL_SERVICE_VALID : HRIL_NO_SRV_SERVICE;
    bool cs = reg && s.csAttach != 2, ps = reg && s.psAttach != 2;
    info.srvDomain = cs && ps ? HRIL_CS_PS_SERVICE : cs ? HRIL_CS_SERVICE : ps ? HRIL_PS_SERVICE : HRIL_NO_DOMAIN_SERVICE;
    info.roamStatus = s.roaming ? HRIL_ROAMING : HRIL_NO_ROAM;
    info.simStatus = simReady ? HRIL_USIM_VALID : HRIL_NO_USIM;
    info.lockStatus = HRIL_SIM_CARD_UNLOCK;
    int tech = reg ? MapRadioTech(s) : RADIO_TECHNOLOGY_UNKNOWN;
    HRilSysMode mode = HRIL_NO_SYSMODE_SERVICE;
    switch (tech) {
        case RADIO_TECHNOLOGY_GSM: mode = HRIL_GSM_MODE; break;
        case RADIO_TECHNOLOGY_WCDMA:
        case RADIO_TECHNOLOGY_HSPA:
        case RADIO_TECHNOLOGY_HSPAP: mode = HRIL_WCDMA_MODE; break;
        case RADIO_TECHNOLOGY_TD_SCDMA: mode = HRIL_TDSCDMA_MODE; break;
        case RADIO_TECHNOLOGY_LTE: mode = HRIL_LTE_MODE; break;
        case RADIO_TECHNOLOGY_LTE_CA: mode = HRIL_LTE_CA_MODE; break;
        case RADIO_TECHNOLOGY_NR: mode = HRIL_NR_MODE; break;
        case RADIO_TECHNOLOGY_1XRTT:
        case RADIO_TECHNOLOGY_EVDO: mode = HRIL_CDMA_MODE; break;
        default: break;
    }
    info.sysMode = mode;
    info.sysModeName = const_cast<char *>(sysNames[mode]);
    info.actType = static_cast<HRilRadioTech>(tech);
    info.actName = const_cast<char *>(sysNames[mode]);
}

void NetworkRefresh(int slot, bool notify)
{
    QmiMsg m;
    if (Ril::Get().nas[slot].Request(NAS_GET_SYSTEM_INFO, m) && m.Ok()) {
        OnSystemInfo(slot, m, notify);
    } else if (Ril::Get().nas[slot].Request(NAS_GET_SERVING_SYSTEM, m) && m.Ok()) {
        OnServing(slot, m, notify);
    }
    QmiMsg g;
    if (Ril::Get().nas[slot].Request(NAS_GET_SIGNAL_INFO, g) && g.Ok() && notify) {
        OnSignal(slot, g);
    }
}

void NetworkOnUp(int slot)
{
    Ril &r = Ril::Get();
    static bool handlerSet[2] = {false, false};
    if (!handlerSet[slot]) {
        handlerSet[slot] = true;
        r.nas[slot].OnIndication([slot](const QmiMsg &m) {
            switch (m.msgId) {
                case NAS_SYSTEM_INFO_IND:
                    Ril::Get().Post([slot, m] { OnSystemInfo(slot, m, true); });
                    break;
                case NAS_GET_SERVING_SYSTEM: /* Serving System indication shares the id */
                    Ril::Get().Post([slot, m] { OnServing(slot, m, true); });
                    break;
                case NAS_SIGNAL_INFO_IND:
                    Ril::Get().Post([slot, m] { OnSignal(slot, m); });
                    break;
                case NAS_NETWORK_TIME_IND:
                    Ril::Get().Post([slot, m] { OnNetworkTime(slot, m); });
                    break;
                default:
                    break;
            }
        });
    }
    /* NAS Bind Subscription (0x0045): TLV 0x01 u8: 0=PRIMARY, 1=SECONDARY.
     * Modem may return QMI_ERR_INTERNAL (3) early at boot before UIM/NAS init;
     * retry like stock qcrilNr (up to 10 attempts). */
    QmiMsg bm;
    bool bs = false;
    for (int attempt = 0; attempt < 10; attempt++) {
        bs = r.nas[slot].Request(NAS_BIND_SUBSCRIPTION,
            TlvWriter().U8(0x01, static_cast<uint8_t>(slot)), bm);
        if (bs && bm.Ok()) break;
        usleep(300000);
    }
    Klog("NAS%d: bind sub %d -> %s (err %u)", slot, slot, bs && bm.Ok() ? "ok" : "failed", bm.error);
    TlvWriter w;
    w.U8(0x10, 0).U8(0x13, 1).U8(0x17, 1).U8(0x18, 0).U8(0x19, 1);
    QmiMsg m;
    r.nas[slot].Request(NAS_REGISTER_INDICATIONS, w, m);
    /* signal indications when crossing these levels */
    TlvWriter c;
    int8_t rssi[] = {-110, -103, -97, -89, -81, -73};
    std::vector<uint8_t> rs = {static_cast<uint8_t>(sizeof(rssi))};
    for (auto v : rssi) rs.push_back(static_cast<uint8_t>(v));
    c.Raw(0x10, rs.data(), rs.size());
    int16_t rsrp[] = {-128, -118, -108, -98, -88};
    std::vector<uint8_t> rp = {static_cast<uint8_t>(sizeof(rsrp) / sizeof(rsrp[0]))};
    for (auto v : rsrp) {
        rp.push_back(static_cast<uint8_t>(v));
        rp.push_back(static_cast<uint8_t>(static_cast<uint16_t>(v) >> 8));
    }
    c.Raw(0x16, rp.data(), rp.size());
    QmiMsg cm;
    r.nas[slot].Request(NAS_CONFIG_SIGNAL_INFO, c, cm);
    QmiMsg pm;
    uint16_t modePref = 0;
    if (r.nas[slot].Request(NAS_GET_SYSTEM_SELECTION_PREFERENCE, pm) && pm.Ok() && pm.GetU16(0x11, modePref)) {
        Log(5, "nas%d mode_pref=0x%04x", slot, modePref);
        if ((modePref & RAT_NR) == 0) {
            TlvWriter pw;
            pw.U16(0x11, static_cast<uint16_t>(modePref | RAT_NR));
            pw.U8(0x17, 0);
            QmiMsg pm2;
            bool ok = r.nas[slot].Request(NAS_SET_SYSTEM_SELECTION_PREFERENCE, pw, pm2, 30000);
            Log(5, "nas%d enable RAT_NR -> sent=%d res=%u err=%u", slot, ok ? 1 : 0, pm2.result, pm2.error);
        }
    }
    NetworkRefresh(slot, true);
}

const HRilNetworkReq g_networkOps = {
    .GetImsRegStatus = ReqGetImsRegStatus,
    .GetSignalStrength = ReqGetSignalStrength,
    .GetCsRegStatus = ReqGetCsRegStatus,
    .GetPsRegStatus = ReqGetPsRegStatus,
    .GetOperatorInfo = ReqGetOperatorInfo,
    .GetNeighboringCellInfoList = ReqGetNeighboringCellInfoList,
    .GetCurrentCellInfo = ReqGetCurrentCellInfo,
    .GetNetworkSearchInformation = ReqGetNetworkSearchInformation,
    .GetNetworkSelectionMode = ReqGetNetworkSelectionMode,
    .SetNetworkSelectionMode = ReqSetNetworkSelectionMode,
    .GetPreferredNetwork = ReqGetPreferredNetwork,
    .SetPreferredNetwork = ReqSetPreferredNetwork,
    .GetPhysicalChannelConfig = ReqGetPhysicalChannelConfig,
    .SetLocateUpdates = ReqSetLocateUpdates,
    .SetNotificationFilter = ReqSetNotificationFilter,
    .SetDeviceState = ReqSetDeviceState,
    .GetRrcConnectionState = ReqGetRrcConnectionState,
    .SetNrOptionMode = ReqSetNrOptionMode,
    .GetNrOptionMode = ReqGetNrOptionMode,
    .GetNrSsbId = nullptr,
};

} // namespace sweetril
