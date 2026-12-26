#!/usr/bin/env python3
"""
Generate a minimal, APK-Signature-Scheme-v2-signed com.android.modulemetadata APK
for Android 15 container boot (satisfies ModuleInfoProvider.systemReady()).
"""
import datetime
import hashlib
import io
import struct
import sys
import zipfile

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa
from cryptography.x509.oid import NameOID

RES_STRING_POOL_TYPE = 0x0001
RES_TABLE_TYPE = 0x0002
RES_XML_TYPE = 0x0003
RES_XML_START_NAMESPACE_TYPE = 0x0100
RES_XML_END_NAMESPACE_TYPE = 0x0101
RES_XML_START_ELEMENT_TYPE = 0x0102
RES_XML_END_ELEMENT_TYPE = 0x0103
RES_XML_RESOURCE_MAP_TYPE = 0x0180
RES_TABLE_PACKAGE_TYPE = 0x0200
RES_TABLE_TYPE_TYPE = 0x0201
RES_TABLE_TYPE_SPEC_TYPE = 0x0202

TYPE_REFERENCE = 0x01
TYPE_STRING = 0x03
TYPE_INT_DEC = 0x10
TYPE_INT_BOOLEAN = 0x12

ANDROID_NS = "http://schemas.android.com/apk/res/android"


def chunk(ctype: int, header_extra: bytes, payload: bytes) -> bytes:
    header_size = 8 + len(header_extra)
    total_size = header_size + len(payload)
    return struct.pack("<HHI", ctype, header_size, total_size) + header_extra + payload


def build_string_pool(strings: list[str]) -> bytes:
    # UTF-16LE string pool (standard Android AXML/ARSC format)
    offsets = []
    blob = bytearray()
    for s in strings:
        offsets.append(len(blob))
        u16 = s.encode("utf-16le")
        nchars = len(u16) // 2
        assert nchars < 0x8000
        blob += struct.pack("<H", nchars) + u16 + b"\x00\x00"
    while len(blob) % 4:
        blob += b"\x00"

    string_count = len(strings)
    style_count = 0
    flags = 0
    strings_start = 28 + 4 * string_count
    styles_start = 0
    header_extra = struct.pack("<IIIII", string_count, style_count, flags, strings_start, styles_start)
    offset_table = b"".join(struct.pack("<I", o) for o in offsets)
    return chunk(RES_STRING_POOL_TYPE, header_extra, offset_table + bytes(blob))


def build_xml_resource_map(res_ids: list[int]) -> bytes:
    return chunk(RES_XML_RESOURCE_MAP_TYPE, b"", b"".join(struct.pack("<I", r) for r in res_ids))


def xml_ns(ctype: int, line: int, prefix_idx: int, uri_idx: int) -> bytes:
    return chunk(ctype, struct.pack("<II", line, 0xFFFFFFFF), struct.pack("<II", prefix_idx, uri_idx))


def xml_start(line: int, ns_idx: int, name_idx: int, attrs: list[tuple[int, int, int, int, int]]) -> bytes:
    # attrs: list of (ns_idx, name_idx, raw_str_idx, val_type, val_data)
    body = struct.pack("<IIHHHHHH", ns_idx, name_idx, 20, 20, len(attrs), 0, 0, 0)
    for ans, aname, araw, atype, adata in attrs:
        body += struct.pack("<IIIHBBi", ans, aname, araw, 8, 0, atype, adata)
    return chunk(RES_XML_START_ELEMENT_TYPE, struct.pack("<II", line, 0xFFFFFFFF), body)


def xml_end(line: int, ns_idx: int, name_idx: int) -> bytes:
    return chunk(RES_XML_END_ELEMENT_TYPE, struct.pack("<II", line, 0xFFFFFFFF), struct.pack("<II", ns_idx, name_idx))


def build_manifest_axml() -> bytes:
    # Strings with Android resource IDs MUST come first, in exact order of res_ids!
    res_attr_names = [
        ("name", 0x01010003),
        ("hasCode", 0x0101000c),
        ("resource", 0x01010025),
        ("minSdkVersion", 0x0101020c),
        ("versionCode", 0x0101021b),
        ("versionName", 0x0101021c),
        ("targetSdkVersion", 0x01010270),
    ]
    strings = [k for k, _ in res_attr_names]
    res_ids = [r for _, r in res_attr_names]

    extra = [
        "android",
        ANDROID_NS,
        "manifest",
        "package",
        "com.android.modulemetadata",
        "15",
        "uses-sdk",
        "application",
        "meta-data",
        "android.content.pm.MODULE_METADATA",
    ]
    strings.extend(extra)
    S = {s: i for i, s in enumerate(strings)}
    NO = 0xFFFFFFFF

    payload = bytearray()
    payload += build_string_pool(strings)
    payload += build_xml_resource_map(res_ids)
    payload += xml_ns(RES_XML_START_NAMESPACE_TYPE, 1, S["android"], S[ANDROID_NS])

    # <manifest package="com.android.modulemetadata" android:versionCode="35" android:versionName="15">
    payload += xml_start(2, NO, S["manifest"], [
        (NO, S["package"], S["com.android.modulemetadata"], TYPE_STRING, S["com.android.modulemetadata"]),
        (S[ANDROID_NS], S["versionCode"], NO, TYPE_INT_DEC, 35),
        (S[ANDROID_NS], S["versionName"], S["15"], TYPE_STRING, S["15"]),
    ])
    # <uses-sdk android:minSdkVersion="35" android:targetSdkVersion="35" />
    payload += xml_start(3, NO, S["uses-sdk"], [
        (S[ANDROID_NS], S["minSdkVersion"], NO, TYPE_INT_DEC, 35),
        (S[ANDROID_NS], S["targetSdkVersion"], NO, TYPE_INT_DEC, 35),
    ])
    payload += xml_end(3, NO, S["uses-sdk"])

    # <application android:hasCode="false">
    payload += xml_start(4, NO, S["application"], [
        (S[ANDROID_NS], S["hasCode"], NO, TYPE_INT_BOOLEAN, 0),
    ])
    # <meta-data android:name="android.content.pm.MODULE_METADATA" android:resource="@0x7f010000" />
    payload += xml_start(5, NO, S["meta-data"], [
        (S[ANDROID_NS], S["name"], S["android.content.pm.MODULE_METADATA"], TYPE_STRING, S["android.content.pm.MODULE_METADATA"]),
        (S[ANDROID_NS], S["resource"], NO, TYPE_REFERENCE, 0x7F010000),
    ])
    payload += xml_end(5, NO, S["meta-data"])
    payload += xml_end(6, NO, S["application"])
    payload += xml_end(7, NO, S["manifest"])
    payload += xml_ns(RES_XML_END_NAMESPACE_TYPE, 7, S["android"], S[ANDROID_NS])

    return chunk(RES_XML_TYPE, b"", bytes(payload))


def build_module_metadata_xml() -> bytes:
    strings = ["module-metadata"]
    NO = 0xFFFFFFFF
    payload = bytearray()
    payload += build_string_pool(strings)
    payload += xml_start(1, NO, 0, [])
    payload += xml_end(1, NO, 0)
    return chunk(RES_XML_TYPE, b"", bytes(payload))


def build_resources_arsc() -> bytes:
    global_pool = build_string_pool(["res/xml/module_metadata.xml"])
    type_strings = build_string_pool(["xml"])
    key_strings = build_string_pool(["module_metadata"])

    # ResTable_typeSpec: id=1 (xml), res0=0, res1=0, entryCount=1, flags=[0]
    type_spec = chunk(RES_TABLE_TYPE_SPEC_TYPE, struct.pack("<BBHI", 1, 0, 0, 1), struct.pack("<I", 0))

    # ResTable_type: header_size = 8 + 12 + 64(ResTable_config) = 84
    config = struct.pack("<I", 64) + b"\x00" * 60
    entries_start = 84 + 4  # after 1 entry offset
    entry = struct.pack("<HHI", 8, 0, 0) + struct.pack("<HBBi", 8, 0, TYPE_STRING, 0)
    res_type = chunk(
        RES_TABLE_TYPE_TYPE,
        struct.pack("<BBHII", 1, 0, 0, 1, entries_start) + config,
        struct.pack("<I", 0) + entry,
    )

    # ResTable_package: header_size = 8 + 4 + 256 + 20 = 288
    pkg_name = "com.android.modulemetadata".encode("utf-16le").ljust(256, b"\x00")
    type_strings_off = 288
    key_strings_off = type_strings_off + len(type_strings)
    pkg_hdr_extra = (
        struct.pack("<I", 0x7F)
        + pkg_name
        + struct.pack("<IIIII", type_strings_off, 1, key_strings_off, 1, 0)
    )
    pkg_chunk = chunk(RES_TABLE_PACKAGE_TYPE, pkg_hdr_extra, type_strings + key_strings + type_spec + res_type)

    return chunk(RES_TABLE_TYPE, struct.pack("<I", 1), global_pool + pkg_chunk)


def lp32(data: bytes) -> bytes:
    return struct.pack("<I", len(data)) + data


def compute_v2_chunk_digest(sections: list[bytes]) -> bytes:
    CHUNK_SZ = 1024 * 1024
    chunk_digests = []
    for sec in sections:
        pos = 0
        if len(sec) == 0:
            chunk_digests.append(hashlib.sha256(b"\xa5" + struct.pack("<I", 0)).digest())
            continue
        while pos < len(sec):
            c = sec[pos:pos + CHUNK_SZ]
            chunk_digests.append(hashlib.sha256(b"\xa5" + struct.pack("<I", len(c)) + c).digest())
            pos += CHUNK_SZ
    top = b"\x5a" + struct.pack("<I", len(chunk_digests)) + b"".join(chunk_digests)
    return hashlib.sha256(top).digest()


def sign_apk_v2(unsigned_zip: bytes) -> bytes:
    # Locate EOCD (no comment, 22 bytes at end)
    eocd_off = unsigned_zip.rfind(b"PK\x05\x06")
    assert eocd_off >= 0 and len(unsigned_zip) - eocd_off == 22
    cd_size, cd_offset = struct.unpack_from("<II", unsigned_zip, eocd_off + 12)
    assert cd_offset + cd_size == eocd_off

    sec1 = unsigned_zip[:cd_offset]
    sec2 = unsigned_zip[cd_offset:eocd_off]
    eocd = bytearray(unsigned_zip[eocd_off:])
    # For digest computation, EOCD's cd_offset field is set to original cd_offset (already is)
    # Wait: per APK v2 spec, EOCD's cd_offset is set to the start of the Signing Block (which equals original cd_offset!)
    root_digest = compute_v2_chunk_digest([sec1, sec2, bytes(eocd)])

    # Generate RSA-2048 key & self-signed X.509 cert
    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    subject = issuer = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "ModuleMetadata")])
    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (
        x509.CertificateBuilder()
        .subject_name(subject)
        .issuer_name(issuer)
        .public_key(key.public_key())
        .serial_number(x509.random_serial_number())
        .not_valid_before(now - datetime.timedelta(days=1))
        .not_valid_after(now + datetime.timedelta(days=3650))
        .sign(key, hashes.SHA256())
    )
    cert_der = cert.public_bytes(serialization.Encoding.DER)
    pub_der = key.public_key().public_bytes(
        serialization.Encoding.DER,
        serialization.PublicFormat.SubjectPublicKeyInfo,
    )

    SIG_ALG_RSA_PKCS1_V1_5_SHA256 = 0x0103
    digests = lp32(lp32(struct.pack("<I", SIG_ALG_RSA_PKCS1_V1_5_SHA256) + lp32(root_digest)))
    certs = lp32(lp32(cert_der))
    additional_attrs = lp32(b"")
    signed_data = digests + certs + additional_attrs

    signature = key.sign(signed_data, padding.PKCS1v15(), hashes.SHA256())
    signatures = lp32(lp32(struct.pack("<I", SIG_ALG_RSA_PKCS1_V1_5_SHA256) + lp32(signature)))
    signer = lp32(signed_data) + signatures + lp32(pub_der)
    v2_block = lp32(lp32(signer))

    # APK Signing Block:
    # uint64 size_of_block (excluding this 8-byte field)
    # pairs: uint64 len, uint32 id=0x7109871a, bytes value
    # uint64 size_of_block (same)
    # 16-byte magic "APK Sig Block 42"
    pair = struct.pack("<QI", 4 + len(v2_block), 0x7109871A) + v2_block
    # Pad to 4096-byte alignment (optional but neat)
    size_of_block = len(pair) + 8 + 16
    sig_block = struct.pack("<Q", size_of_block) + pair + struct.pack("<Q", size_of_block) + b"APK Sig Block 42"

    new_cd_offset = cd_offset + len(sig_block)
    struct.pack_into("<I", eocd, 16, new_cd_offset)
    return sec1 + sig_block + sec2 + bytes(eocd)


def write_aligned(zf: zipfile.ZipFile, buf: io.BytesIO, name: str, data: bytes, align: int = 4) -> None:
    zi = zipfile.ZipInfo(name, date_time=(2026, 1, 1, 0, 0, 0))
    zi.compress_type = zipfile.ZIP_STORED
    # Local file header is 30 bytes + len(name) + len(extra)
    hdr_end = buf.tell() + 30 + len(name.encode("utf-8"))
    pad = (align - (hdr_end % align)) % align
    if pad:
        zi.extra = b"\x00" * pad
    zf.writestr(zi, data)


def main():
    out_path = sys.argv[1]
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", compression=zipfile.ZIP_STORED) as zf:
        write_aligned(zf, buf, "AndroidManifest.xml", build_manifest_axml(), 4)
        write_aligned(zf, buf, "resources.arsc", build_resources_arsc(), 4)
        write_aligned(zf, buf, "res/xml/module_metadata.xml", build_module_metadata_xml(), 4)
    signed = sign_apk_v2(buf.getvalue())
    with open(out_path, "wb") as f:
        f.write(signed)
    print(f"Wrote {out_path} ({len(signed)} bytes, 4-byte aligned, APK v2 signed)")


if __name__ == "__main__":
    main()
