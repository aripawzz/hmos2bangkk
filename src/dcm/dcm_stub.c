#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <hilog/log.h>

#undef LOG_DOMAIN
#undef LOG_TAG
#define LOG_DOMAIN 0xD002510
#define LOG_TAG "DcmStub"

struct DcmBlob {
    uint32_t size;
    uint8_t *data;
};

struct DcmCertChain {
    uint32_t certCount;
    struct DcmBlob *certs;
};

/* Minimal valid DER-encoded self-signed X.509 v3 dummy cert (for local stub testing) */
static const uint8_t kDummyDerCert[] = {
    0x30, 0x81, 0x9f, 0x30, 0x47, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x01, 0x01,
    0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02,
    0x30, 0x0f, 0x31, 0x0d, 0x30, 0x0b, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x04, 'D', 'C', 'M', '0',
    0x30, 0x1e, 0x17, 0x0d, '2', '5', '0', '1', '0', '1', '0', '0', '0', '0', '0', '0', 'Z',
                0x17, 0x0d, '3', '5', '0', '1', '0', '1', '0', '0', '0', '0', '0', '0', 'Z',
    0x30, 0x0f, 0x31, 0x0d, 0x30, 0x0b, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x04, 'D', 'C', 'M', '0',
    0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01,
    0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04,
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10,
    0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20,
    0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f, 0x30,
    0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f, 0x40
};

static int32_t FillDummyCertChain(struct DcmCertChain *chain) {
    if (!chain || !chain->certs || chain->certCount == 0) return -3;
    if (chain->certs[0].data && chain->certs[0].size >= sizeof(kDummyDerCert)) {
        memcpy(chain->certs[0].data, kDummyDerCert, sizeof(kDummyDerCert));
        chain->certs[0].size = sizeof(kDummyDerCert);
    }
    chain->certCount = 1;
    return 0;
}

int32_t DcmIncAttestIds(void *self, void *p1, void *p2, void *p3, void *p4) {
    (void)self; (void)p1; (void)p2; (void)p3; (void)p4;
    HILOG_INFO(LOG_CORE, "DcmStub: DcmIncAttestIds called");
    return -1;
}

/* CertChainParser::Parse(blob, argNum=3):
 *   uint32_t certCount (=3)
 *   3 x { uint32_t len; uint8_t data[len]; pad to 4 bytes }
 */
static int32_t FillSerializedCertChain(void *outBuf, uint32_t *outLen) {
    if (!outBuf || !outLen || *outLen < 64) return -9;
    static const char *const kParts[3] = { "DCM_STUB_KEY", "DCM_STUB_SIG", "DCM_STUB_CERT" };
    uint8_t *dst = (uint8_t *)outBuf;
    uint32_t off = 4;
    uint32_t count = 3;
    memcpy(dst, &count, 4);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t len = (uint32_t)strlen(kParts[i]);
        uint32_t aligned = (len + 3u) & ~3u;
        if (off + 4u + aligned > *outLen) return -9;
        memcpy(dst + off, &len, 4);
        off += 4u;
        memset(dst + off, 0, aligned);
        memcpy(dst + off, kParts[i], len);
        off += aligned;
    }
    *outLen = off;
    return 0;
}

int32_t DcmIncAttestIdsSecInfo(void *self, void *secInfo, void *outBuf, uint32_t *outLen) {
    (void)self; (void)secInfo;
    HILOG_INFO(LOG_CORE, "DcmStub: DcmIncAttestIdsSecInfo called (outLen=%u)", outLen ? *outLen : 0);
    return FillSerializedCertChain(outBuf, outLen);
}

int32_t DcmIncAttestIdsLegacy(void *self, void *p1, void *p2, void *p3, void *p4) {
    (void)self; (void)p1; (void)p2; (void)p3; (void)p4;
    HILOG_INFO(LOG_CORE, "DcmStub: DcmIncAttestIdsLegacy called");
    return -1;
}

int32_t DcmIncGenAnonCertReq(void *self, void *inBlob, void *outBuf, uint32_t *outLen) {
    (void)self; (void)inBlob;
    HILOG_INFO(LOG_CORE, "DcmStub: DcmIncGenAnonCertReq called (outLen=%u)", outLen ? *outLen : 0);
    return FillSerializedCertChain(outBuf, outLen);
}

int32_t DcmIncGenCertUpdateReq(void *self, void *inBlob, void *outBuf, uint32_t *outLen) {
    (void)self; (void)inBlob;
    HILOG_INFO(LOG_CORE, "DcmStub: DcmIncGenCertUpdateReq called");
    if (!outBuf || !outLen || *outLen < 16) return -9;
    *outLen = 0;
    return 0;
}

int32_t DcmIncRenewCert(void *self, void *inBlob) {
    (void)self; (void)inBlob;
    HILOG_INFO(LOG_CORE, "DcmStub: DcmIncRenewCert called");
    return 0;
}

int32_t DcmIncGetCertState(void *self, uint32_t *state) {
    (void)self;
    HILOG_INFO(LOG_CORE, "DcmStub: DcmIncGetCertState called");
    if (state) *state = 0;
    return 0;
}

int32_t DcmIncGetEvents(void *self, void *p1, void *p2) {
    (void)self; (void)p1; (void)p2;
    return 0;
}

int32_t DcmIncGetVersion(void *self, uint32_t *major, uint32_t *minor) {
    (void)self;
    if (major) *major = 1;
    if (minor) *minor = 0;
    return 0;
}

struct DcmIfVtable {
    void *attestIds;
    void *attestIdsSecInfo;
    void *attestIdsLegacy;
    void *genAnonCertReq;
    void *genCertUpdateReq;
    void *renewCert;
    void *getCertState;
    void *getEvents;
    void *getVersion;
};

void *DeviceCertificateManagerInterfacesImplGetInstance(void) {
    HILOG_INFO(LOG_CORE, "DcmStub: DeviceCertificateManagerInterfacesImplGetInstance");
    struct DcmIfVtable *vt = (struct DcmIfVtable *)calloc(1, sizeof(struct DcmIfVtable));
    if (!vt) return NULL;
    vt->attestIds = (void *)DcmIncAttestIds;
    vt->attestIdsSecInfo = (void *)DcmIncAttestIdsSecInfo;
    vt->attestIdsLegacy = (void *)DcmIncAttestIdsLegacy;
    vt->genAnonCertReq = (void *)DcmIncGenAnonCertReq;
    vt->genCertUpdateReq = (void *)DcmIncGenCertUpdateReq;
    vt->renewCert = (void *)DcmIncRenewCert;
    vt->getCertState = (void *)DcmIncGetCertState;
    vt->getEvents = (void *)DcmIncGetEvents;
    vt->getVersion = (void *)DcmIncGetVersion;
    return vt;
}

void DeviceCertificateManagerInterfacesImplRelease(void *inst) {
    free(inst);
}
