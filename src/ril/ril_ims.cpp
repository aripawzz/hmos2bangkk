/*
 * bangkk/sweet RIL: VoLTE / VoNR on the modem's own IMS stack (DSDS dual-SIM).
 *
 * On SM6375 the IMS client (SIP, voice media) runs on the modem. Android
 * drives it from userspace through QMI services; we do the same, for both
 * SIM slots, and report live IMS registration state back to HarmonyOS
 * (HNOTI_NETWORK_IMS_REG_STATUS_UPDATED / GetImsRegStatus / LteImsSwitch):
 *
 *  - NAS  Set System Selection Preference, Voice Domain Preference: PS only
 *         or PS preferred (per slot, updated by SetCallPreferenceMode)
 *  - IMS settings (0x12) Set IMS Services Enabled Setting (per slot):
 *         VoLTE, IMS, UT, SMS over IMS, USSD over IMS
 *  - IMSA (0x21) registration / service status (per slot), logged and
 *         forwarded to HarmonyOS via HNOTI_NETWORK_IMS_REG_STATUS_UPDATED
 *  - IMS DCM (0x302) / WDS-ims fallback for the "ims" APN when the modem
 *         stays unregistered on LTE/NR (with WDS_BIND_SUBSCRIPTION per slot)
 *  - PDC (0x24) active carrier configuration (MBN) diagnostics
 *
 * Copyright (c) 2026 hmos2sweet / hmos2bangkk. Apache-2.0.
 */
#include "ril.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <memory>
#include <mutex>
#include <thread>
#include <unistd.h>
#include <vector>

namespace sweetril {
namespace {

enum : uint32_t {
    QMI_SVC_IMS = 0x12,
    QMI_SVC_PDC = 0x24,
    QMI_SVC_IMSA = 0x21,
    QMI_SVC_IMSDCM = 0x302,
};

enum : uint16_t {
    IMS_SET_SERVICES_ENABLED = 0x008F,
    IMS_GET_SERVICES_ENABLED = 0x0090,
    IMS_BIND_SUBSCRIPTION = 0x0098,
    IMSA_GET_REG_STATUS = 0x0020,
    IMSA_GET_SERVICES_STATUS = 0x0021,
    IMSA_REGISTER_INDICATIONS = 0x0022,
    IMSA_REG_STATUS_IND = 0x0023,
    IMSA_SERVICES_STATUS_IND = 0x0024,
    IMSA_BIND_SUBSCRIPTION = 0x0033,
    IMSDCM_PDP_ACTIVATE = 0x0020,
    PDC_REGISTER = 0x0020,
    PDC_GET_SELECTED_CONFIG = 0x0022,
    PDC_LIST_CONFIGS = 0x0024,
    PDC_GET_CONFIG_INFO = 0x0028,
    WDS_GET_PROFILE_LIST = 0x002A,
    WDS_GET_PROFILE_SETTINGS = 0x002B,
    WDS_CREATE_PROFILE = 0x0027,
    WDS_START_NETWORK = 0x0020,
    WDS_GET_CURRENT_SETTINGS = 0x002D,
    WDS_SET_IP_FAMILY = 0x004D,
};

QmiClient g_ims[2]{{QMI_SVC_IMS, "IMS0"}, {QMI_SVC_IMS, "IMS1"}};
QmiClient g_imsa[2]{{QMI_SVC_IMSA, "IMSA0"}, {QMI_SVC_IMSA, "IMSA1"}};
QmiClient g_imsdcm{QMI_SVC_IMSDCM, "IMSDCM"};
QmiClient g_pdc{QMI_SVC_PDC, "PDC"};

std::atomic<uint32_t> g_regStatus[2]{{0}, {0}};    /* 0 not, 1 registering, 2 registered */
std::atomic<uint32_t> g_voiceStatus[2]{{0}, {0}};  /* 0 unavail, 1 limited, 2 available */
std::atomic<uint32_t> g_smsStatus[2]{{0}, {0}};    /* 0 unavail, 1 limited, 2 available */
bool g_imsBound[2] = {false, false};
std::mutex g_imsMu;

bool ParamOn(const char *name, bool def)
{
    using GetParameterFn = int (*)(const char *, const char *, char *, unsigned int);
    static GetParameterFn get = [] {
        void *h = dlopen("libbegetutil.z.so", RTLD_NOW);
        return h ? reinterpret_cast<GetParameterFn>(dlsym(h, "GetParameter")) : nullptr;
    }();
    if (get == nullptr) {
        return def;
    }
    char v[16] = {0};
    if (get(name, "", v, sizeof(v)) <= 0 || v[0] == 0) {
        return def;
    }
    return v[0] == '1' || v[0] == 't' || v[0] == 'y';
}

bool OnLteOrNr(int slot)
{
    Ril &r = Ril::Get();
    std::lock_guard<std::mutex> lk(r.stateMu);
    const ServingInfo &s = r.serving[slot];
    if (!s.valid || s.regState != 1 || s.psAttach != 1) {
        return false;
    }
    for (auto rif : s.radioIfs) {
        if (rif == 0x08 /* LTE */ || rif == 0x0C /* NR */) {
            return true;
        }
    }
    return false;
}

void NotifyImsReg(int slot)
{
    HRilImsRegStatusInfo info = {};
    ImsFillRegStatus(slot, REG_NOTIFY_TYPE, info);
    Ril::Get().Notify(D_NETWORK, slot, HNOTI_NETWORK_IMS_REG_STATUS_UPDATED, &info, sizeof(info));
}

void SetVoiceDomainInternal(int slot, int32_t callPrefMode)
{
    if (!Ril::Get().nas[slot].Up()) {
        return;
    }
    uint32_t pref = 0x03; /* PS preferred */
    switch (callPrefMode) {
        case HRIL_CALL_MODE_CS_ONLY: pref = 0x00; break;
        case HRIL_CALL_MODE_CS_1ST_PS_2ND: pref = 0x02; break;
        case HRIL_CALL_MODE_PS_ONLY: pref = 0x01; break;
        case HRIL_CALL_MODE_PS_1ST_CS_2ND:
        default:
            pref = ParamOn("persist.sweet.volte_only", false) ? 0x01 : 0x03;
            break;
    }
    QmiMsg m;
    bool sent = Ril::Get().nas[slot].Request(NAS_SET_SYSTEM_SELECTION_PREFERENCE,
        TlvWriter().U8(0x17, 0x01 /* permanent */).U32(0x23, pref), m);
    Klog("ims[slot %d]: voice domain pref=%u -> %s (err %u)", slot, pref,
        sent && m.Ok() ? "ok" : "failed", m.error);
}

void EnableImsServicesInternal(int slot, bool enabled)
{
    std::lock_guard<std::mutex> lk(g_imsMu);
    if (!g_ims[slot].WaitUp(1000)) {
        Klog("ims[slot %d]: IMS settings service not present", slot);
        return;
    }
    if (!g_imsBound[slot]) {
        /* IMSS Bind Subscription (0x0098): TLV 0x01 u32: 0=PRIMARY, 1=SECONDARY */
        QmiMsg bm;
        bool bs = g_ims[slot].Request(IMS_BIND_SUBSCRIPTION,
            TlvWriter().U32(0x01, static_cast<uint32_t>(slot)), bm);
        Klog("ims[slot %d]: IMS bind sub %d -> %s (err %u)", slot, slot,
            bs && bm.Ok() ? "ok" : "failed", bm.error);
        if (bs && bm.Ok()) g_imsBound[slot] = true;
    }
    uint8_t en = enabled ? 1 : 0;
    TlvWriter w;
    w.U8(0x10, en)  /* VoLTE */
        .U8(0x18, en)  /* IMS service */
        .U8(0x19, en)  /* UT: supplementary services over IMS */
        .U8(0x1A, en)  /* SMS over IMS */
        .U8(0x1C, en); /* USSD over IMS */
    QmiMsg m;
    bool sent = g_ims[slot].Request(IMS_SET_SERVICES_ENABLED, w, m);
    Klog("ims[slot %d]: set VoLTE/IMS=%u -> %s (err %u)", slot, en,
        sent && m.Ok() ? "ok" : "failed", m.error);
    QmiMsg g;
    if (g_ims[slot].Request(IMS_GET_SERVICES_ENABLED, g) && g.Ok()) {
        uint8_t volte = 0, reg = 0;
        g.GetU8(0x11, volte);
        g.GetU8(0x19, reg);
        Klog("ims[slot %d]: settings now VoLTE %u, IMS registration %u", slot, volte, reg);
    }
}

void OnImsa(int slot, const QmiMsg &m)
{
    if (m.msgId == IMSA_REG_STATUS_IND) {
        uint32_t st = 0, tech = 0;
        uint16_t code = 0;
        std::string msg;
        if (!m.GetU32(0x11, st)) {
            /* fallback to legacy u8 TLV 0x01 if present */
            uint8_t legacy = 0;
            if (m.GetU8(0x01, legacy)) st = legacy;
        }
        m.GetU32(0x13, tech);
        m.GetU16(0x10, code);
        m.GetStr(0x12, msg);
        uint32_t prev = g_regStatus[slot].exchange(st);
        Klog("ims[slot %d]: registration %s (tech %u, code %u %s)", slot,
            st == 2 ? "REGISTERED" : st == 1 ? "registering" : "not registered",
            tech, code, msg.c_str());
        if (prev != st) {
            NotifyImsReg(slot);
        }
    } else if (m.msgId == IMSA_SERVICES_STATUS_IND) {
        bool changed = false;
        uint32_t voice = 0, sms = 0;
        if (m.GetU32(0x11, voice)) {
            if (g_voiceStatus[slot].exchange(voice) != voice) changed = true;
            Klog("ims[slot %d]: voice service %s", slot,
                voice == 2 ? "available (VoLTE ready)" : voice == 1 ? "limited" : "unavailable");
        }
        if (m.GetU32(0x10, sms)) {
            if (g_smsStatus[slot].exchange(sms) != sms) changed = true;
        }
        if (changed) {
            NotifyImsReg(slot);
        }
    }
}

void ImsaUp(int slot)
{
    static bool handler[2] = {false, false};
    if (!handler[slot]) {
        handler[slot] = true;
        g_imsa[slot].OnIndication([slot](const QmiMsg &m) { OnImsa(slot, m); });
    }
    /* IMSA Bind Subscription (0x0033): optional TLV 0x10 u32: 0=PRIMARY, 1=SECONDARY */
    QmiMsg bm;
    bool bs = g_imsa[slot].Request(IMSA_BIND_SUBSCRIPTION,
        TlvWriter().U32(0x10, static_cast<uint32_t>(slot)), bm);
    Klog("ims[slot %d]: IMSA bind sub %d -> %s (err %u)", slot, slot,
        bs && bm.Ok() ? "ok" : "failed", bm.error);
    QmiMsg m;
    g_imsa[slot].Request(IMSA_REGISTER_INDICATIONS, TlvWriter().U8(0x10, 1).U8(0x11, 1), m);
    QmiMsg s;
    if (g_imsa[slot].Request(IMSA_GET_REG_STATUS, s) && s.Ok()) {
        uint32_t st = 0, tech = 0;
        if (!s.GetU32(0x12, st)) {
            uint8_t legacy = 0;
            if (s.GetU8(0x10, legacy)) st = legacy;
        }
        s.GetU32(0x14, tech);
        g_regStatus[slot] = st;
        Klog("ims[slot %d]: registration status %u (tech %u)", slot, st, tech);
    }
    QmiMsg sv;
    if (g_imsa[slot].Request(IMSA_GET_SERVICES_STATUS, sv) && sv.Ok()) {
        uint32_t voice = 0, sms = 0;
        if (sv.GetU32(0x11, voice)) g_voiceStatus[slot] = voice;
        if (sv.GetU32(0x10, sms)) g_smsStatus[slot] = sms;
        Klog("ims[slot %d]: initial service status voice=%u sms=%u", slot, voice, sms);
    }
    NotifyImsReg(slot);
}

/* id of the WDS profile whose APN is "ims" (created if missing) */
int ImsProfile()
{
    Ril &r = Ril::Get();
    QmiMsg l;
    if (r.wds.Request(WDS_GET_PROFILE_LIST, TlvWriter().U8(0x10, 0 /* 3GPP */), l) && l.Ok() && l.Has(0x01)) {
        Reader rd = l.R(0x01);
        uint8_t n = rd.U8();
        for (uint8_t i = 0; i < n && rd.Ok(); i++) {
            uint8_t type = rd.U8();
            uint8_t idx = rd.U8();
            std::string name = rd.Str8();
            uint8_t id[2] = {type, idx};
            QmiMsg ps;
            if (r.wds.Request(WDS_GET_PROFILE_SETTINGS, TlvWriter().Raw(0x01, id, 2), ps) && ps.Ok()) {
                std::string apn;
                ps.GetStr(0x14, apn);
                if (strcasecmp(apn.c_str(), "ims") == 0) {
                    Klog("ims: WDS profile %u (%s) has APN ims", idx, name.c_str());
                    return idx;
                }
            }
        }
    }
    TlvWriter w;
    w.U8(0x01, 0).Str(0x10, "IMS").U8(0x11, 0x03 /* IPv4v6 */).Str(0x14, "ims").U8(0x1F, 1 /* P-CSCF via PCO */)
        .U8(0x22, 1 /* IMCN */);
    QmiMsg c;
    if (r.wds.Request(WDS_CREATE_PROFILE, w, c) && c.Ok() && c.Has(0x01)) {
        Reader rd = c.R(0x01);
        rd.U8();
        uint8_t idx = rd.U8();
        Klog("ims: created WDS profile %u for APN ims", idx);
        return idx;
    }
    Klog("ims: no WDS profile for the ims APN (err %u)", c.error);
    return 0;
}

void ActivateImsPdn(int slot)
{
    int profile = ImsProfile();
    if (!g_imsdcm.WaitUp(500)) {
        static std::unique_ptr<QmiClient> wdsIms[2];
        if (!wdsIms[slot]) {
            uint32_t node = 0, port = 0;
            Ril::Get().wds.Endpoint(node, port);
            wdsIms[slot] = std::make_unique<QmiClient>(QMI_SVC_WDS, slot == 0 ? "WDS-ims0" : "WDS-ims1");
            wdsIms[slot]->Attach(node, port);
            BindDataSub(*wdsIms[slot], slot);
            BindDataMux(*wdsIms[slot], slot == 0 ? 4 : 3);
        }
        for (uint8_t fam : {6, 4}) {
            QmiMsg fm;
            wdsIms[slot]->Request(WDS_SET_IP_FAMILY, TlvWriter().U8(0x01, fam), fm);
            TlvWriter sw;
            sw.Str(0x14, "ims").U8(0x19, fam);
            if (profile > 0) sw.U8(0x31, static_cast<uint8_t>(profile));
            QmiMsg sm;
            bool ok = wdsIms[slot]->Request(WDS_START_NETWORK, sw, sm, 15000);
            uint32_t handle = 0;
            sm.GetU32(0x01, handle);
            uint16_t why = 0;
            sm.GetU16(0x10, why);
            int16_t vt = 0, vr = 0;
            if (sm.Has(0x11)) {
                Reader r = sm.R(0x11);
                vt = r.S16();
                vr = r.S16();
            }
            Klog("ims[slot %d]: WDS start ims (IPv%u, prof %d) -> ok=%d res=%u err=%u handle=0x%x why=%u v=%d/%d",
                slot, fam, profile, ok ? 1 : 0, sm.result, sm.error, handle, why, vt, vr);
            if (ok && sm.Ok()) {
                QmiMsg cs;
                if (wdsIms[slot]->Request(WDS_GET_CURRENT_SETTINGS, TlvWriter().U32(0x10, 0x3FFF), cs) && cs.Ok()) {
                    for (auto &kv : cs.tlv) {
                        if (kv.first == 0x1E || kv.first == 0x24 || kv.first == 0x29 || kv.first == 0x2A ||
                            kv.first == 0x15 || kv.first == 0x16 || kv.first == 0x20 || kv.first == 0x21 ||
                            kv.first == 0x10) {
                            Klog("ims[slot %d]: WDS settings tlv 0x%02x: %s", slot, kv.first,
                                HexEncode(kv.second).c_str());
                        }
                    }
                }
                return;
            }
        }
        return;
    }
    static bool handler = false;
    if (!handler) {
        handler = true;
        g_imsdcm.OnIndication([](const QmiMsg &m) {
            if (m.msgId == IMSDCM_PDP_ACTIVATE) {
                uint8_t id = 0;
                m.GetU8(0x01, id);
                std::string addr;
                if (m.Has(0x11)) {
                    Reader r = m.R(0x11);
                    r.U32();
                    addr = r.Str8();
                }
                Klog("ims: IMS PDN %u up (result %u err %u) %s", id, m.result, m.error, addr.c_str());
            }
        });
    }
    for (uint32_t fam : {0u /* v4 */, 1u /* v6 */}) {
        std::vector<uint8_t> p;
        const char *apn = "ims";
        p.push_back(static_cast<uint8_t>(strlen(apn)));
        p.insert(p.end(), apn, apn + strlen(apn));
        auto u32 = [&p](uint32_t v) {
            for (int i = 0; i < 4; i++) p.push_back(static_cast<uint8_t>(v >> (8 * i)));
        };
        u32(0x00);          /* APN type IMS */
        u32(0x01);          /* RAT LTE */
        u32(fam);
        u32(static_cast<uint32_t>(profile));
        static uint32_t seq = 1;
        QmiMsg m;
        bool sent = g_imsdcm.Request(IMSDCM_PDP_ACTIVATE,
            TlvWriter().Raw(0x01, p.data(), p.size()).U32(0x10, seq++), m);
        Klog("ims[slot %d]: IMS PDN request (%s, profile %d) -> %s (err %u)", slot,
            fam ? "IPv6" : "IPv4", profile, sent && m.Ok() ? "accepted" : "refused", m.error);
    }
}

void LogCarrierConfig()
{
    if (!g_pdc.WaitUp(500)) {
        return;
    }
    static std::mutex pdcMu;
    static std::condition_variable pdcCv;
    static bool pdcListDone = false;
    struct PdcEntry { std::vector<uint8_t> body; std::string idHex; };
    static std::vector<PdcEntry> pdcConfigs;
    static bool handler = false;
    if (!handler) {
        handler = true;
        g_pdc.OnIndication([](const QmiMsg &m) {
            if (m.msgId == PDC_GET_SELECTED_CONFIG) {
                std::string id;
                if (const auto *v = m.Get(0x11)) {
                    id = HexEncode(v->size() > 1 ? std::vector<uint8_t>(v->begin() + 1, v->end()) : *v);
                }
                Klog("ims: active carrier config (MBN) id %s", id.empty() ? "none" : id.c_str());
            } else if (m.msgId == PDC_LIST_CONFIGS) {
                std::lock_guard<std::mutex> lk(pdcMu);
                pdcConfigs.clear();
                if (m.Has(0x11)) {
                    Reader r = m.R(0x11);
                    uint8_t n = r.U8();
                    Klog("ims: %u carrier configs on the modem", n);
                    for (uint8_t i = 0; i < n && r.Ok(); i++) {
                        uint32_t type = r.U32();
                        uint8_t len = r.U8();
                        std::vector<uint8_t> id = r.Bytes(len);
                        if (!r.Ok()) break;
                        std::vector<uint8_t> body;
                        for (int k = 0; k < 4; k++) body.push_back(static_cast<uint8_t>(type >> (8 * k)));
                        body.push_back(len);
                        body.insert(body.end(), id.begin(), id.end());
                        pdcConfigs.push_back({std::move(body), HexEncode(id)});
                    }
                }
                pdcListDone = true;
                pdcCv.notify_all();
            } else if (m.msgId == PDC_GET_CONFIG_INFO) {
                std::string desc;
                if (m.Has(0x12)) {
                    Reader r = m.R(0x12);
                    desc = r.Str8();
                }
                uint32_t ver = 0, tok = 0;
                m.GetU32(0x13, ver);
                m.GetU32(0x10, tok);
                std::string idHex;
                if (tok >= 100 && tok - 100 < pdcConfigs.size()) {
                    idHex = pdcConfigs[tok - 100].idHex;
                }
                Klog("ims: MBN '%s' ver=0x%08x id=%s", desc.c_str(), ver, idHex.c_str());
            }
        });
    }
    {
        std::lock_guard<std::mutex> lk(pdcMu);
        pdcListDone = false;
        pdcConfigs.clear();
    }
    QmiMsg r;
    g_pdc.Request(PDC_REGISTER, TlvWriter().U8(0x10, 1), r);
    QmiMsg a;
    g_pdc.Request(PDC_GET_SELECTED_CONFIG, TlvWriter().U32(0x01, 1 /* software */).U32(0x10, 1), a);
    QmiMsg b;
    g_pdc.Request(PDC_LIST_CONFIGS, TlvWriter().U32(0x10, 2).U32(0x11, 1), b);
    std::vector<PdcEntry> cfgs;
    {
        std::unique_lock<std::mutex> lk(pdcMu);
        pdcCv.wait_for(lk, std::chrono::seconds(2), [] { return pdcListDone; });
        cfgs = pdcConfigs;
    }
    for (size_t i = 0; i < cfgs.size(); i++) {
        QmiMsg q;
        g_pdc.Request(PDC_GET_CONFIG_INFO, TlvWriter().Raw(0x01, cfgs[i].body.data(), cfgs[i].body.size())
            .U32(0x10, 100 + static_cast<uint32_t>(i)), q);
    }
}

void ImsThread()
{
    /* wait for the core services */
    Ril &r = Ril::Get();
    while (!r.nas[0].Up() || !r.wds.Up()) {
        sleep(2);
    }
    sleep(5);
    bool sw[2] = {
        ParamOn("persist.telephony.imsswitch0", true),
        ParamOn("persist.telephony.imsswitch1", true),
    };
    {
        std::lock_guard<std::mutex> lk(r.stateMu);
        r.imsSwitch[0] = sw[0];
        r.imsSwitch[1] = sw[1];
    }
    for (int s = 0; s < 2; s++) {
        int32_t pref;
        {
            std::lock_guard<std::mutex> lk(r.stateMu);
            pref = r.callPrefMode[s];
        }
        SetVoiceDomainInternal(s, pref);
        EnableImsServicesInternal(s, sw[s]);
        if (g_imsa[s].WaitUp(2000)) {
            ImsaUp(s);
        } else {
            Klog("ims[slot %d]: IMSA service not present", s);
        }
    }
    LogCarrierConfig();
    int unregisteredOnLte[2] = {0, 0};
    bool pdnAsked[2] = {false, false};
    for (;;) {
        sleep(10);
        for (int s = 0; s < 2; s++) {
            bool imsOn = false;
            {
                std::lock_guard<std::mutex> lk(r.stateMu);
                imsOn = r.imsSwitch[s];
            }
            if (!imsOn || !OnLteOrNr(s)) {
                unregisteredOnLte[s] = 0;
                continue;
            }
            if (g_regStatus[s] == 2) {
                unregisteredOnLte[s] = 0;
                continue;
            }
            /* 20 s on LTE/NR without IMS registration: ask for the IMS PDN */
            if (++unregisteredOnLte[s] >= 2 && !pdnAsked[s]) {
                pdnAsked[s] = true;
                ActivateImsPdn(s);
            }
            /* the SIM may arrive late: enable the services again from time to time */
            if (unregisteredOnLte[s] % 30 == 0) {
                EnableImsServicesInternal(s, true);
                pdnAsked[s] = false;
            }
        }
    }
}
} // namespace

bool ImsVoiceReady(int slot)
{
    if (slot < 0 || slot > 1) return false;
    return g_regStatus[slot] == 2 && g_voiceStatus[slot] == 2;
}

void ImsFillRegStatus(int slot, int32_t notifyType, HRilImsRegStatusInfo &info)
{
    info = {};
    info.notifyType = notifyType;
    if (slot < 0 || slot > 1) return;
    bool reg = (g_regStatus[slot].load() == 2);
    info.regInfo = reg ? 1 : 0;
    int32_t ext = 0;
    if (reg) {
        if (g_voiceStatus[slot].load() >= 1) ext |= 0x01; /* NETWORK_IMS_REG_FEATURE_TYPE_VOLTE */
        if (g_smsStatus[slot].load() >= 1) ext |= 0x02;   /* NETWORK_IMS_REG_FEATURE_TYPE_SMS */
    }
    info.extInfo = ext;
}

void ImsSetEnabled(int slot, bool enabled)
{
    if (slot < 0 || slot > 1) return;
    EnableImsServicesInternal(slot, enabled);
    if (!enabled) {
        g_regStatus[slot] = 0;
        g_voiceStatus[slot] = 0;
        NotifyImsReg(slot);
    }
}

void ImsSetVoiceDomain(int slot, int32_t callPrefMode)
{
    if (slot < 0 || slot > 1) return;
    SetVoiceDomainInternal(slot, callPrefMode);
}

void ImsInit()
{
    auto &w = ServiceWatcher::Get();
    for (int s = 0; s < 2; s++) {
        w.Add(&g_ims[s]);
        w.Add(&g_imsa[s]);
    }
    w.Add(&g_imsdcm);
    w.Add(&g_pdc);
    std::thread(ImsThread).detach();
}

} // namespace sweetril
