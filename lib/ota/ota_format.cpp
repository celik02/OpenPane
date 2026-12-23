/* ---------------------------------------------------------------------------
 * ota_format.cpp — see ota_format.hpp.
 * ------------------------------------------------------------------------- */

#include "ota/ota_format.hpp"
#include "crc32.hpp"
#include "json.hpp"
#include <string.h>

uint32_t fw_image_crc(const uint8_t *image, uint32_t size)
{
    static const uint8_t zero[4] = {0, 0, 0, 0};
    if (size < FW_HEADER_CRC_OFFSET + 4)
        return crc32(image, size);
    uint32_t c = crc32_update(CRC32_INIT, image, FW_HEADER_CRC_OFFSET);
    c = crc32_update(c, zero, 4);                                   /* crc field as 0 */
    c = crc32_update(c, image + FW_HEADER_CRC_OFFSET + 4, size - FW_HEADER_CRC_OFFSET - 4);
    return crc32_final(c);
}

FwCheck fw_check_image(const uint8_t *image, uint32_t max_size)
{
    FirmwareHeader h;
    memcpy(&h, image + ota::HEADER_OFFSET, sizeof h);   /* flash may be unaligned-safe, but be explicit */
    if (h.magic != ota::FW_MAGIC || h.header_version != 1)
        return FwCheck::NO_HEADER;
    if (h.image_size < ota::HEADER_OFFSET + sizeof h || h.image_size > max_size)
        return FwCheck::BAD_SIZE;
    if (fw_image_crc(image, h.image_size) != h.crc32)
        return FwCheck::BAD_CRC;
    return FwCheck::OK;
}

const char *fw_check_name(FwCheck c)
{
    switch (c) {
    case FwCheck::OK:        return "ok";
    case FwCheck::NO_HEADER: return "no firmware header";
    case FwCheck::BAD_SIZE:  return "bad image size";
    case FwCheck::BAD_CRC:   return "CRC mismatch";
    }
    return "?";
}

void ota_meta_fill(OtaMetadata *m, uint32_t src, uint32_t size, uint32_t crc, uint32_t version)
{
    m->magic      = ota::META_MAGIC;
    m->src_addr   = src;
    m->image_size = size;
    m->image_crc  = crc;
    m->fw_version = version;
    m->meta_crc   = crc32(m, offsetof(OtaMetadata, meta_crc));
}

bool ota_meta_valid(const OtaMetadata &m)
{
    /* Erased flash reads 0xFFFFFFFF, so a blank sector fails the magic. The
     * CRC catches a metadata write that was interrupted half-way. */
    return m.magic == ota::META_MAGIC &&
           m.meta_crc == crc32(&m, offsetof(OtaMetadata, meta_crc)) &&
           m.image_size > 0 && m.image_size <= ota::SLOT_A_SIZE;
}

static bool parse_hex32(const char *s, uint32_t *out)
{
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    uint32_t v = 0;
    int n = 0;
    for (; *s; ++s, ++n) {
        char c = *s;
        uint32_t d;
        if (c >= '0' && c <= '9')      d = static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t>(c - 'A' + 10);
        else return false;
        if (n >= 8)
            return false;
        v = (v << 4) | d;
    }
    if (n == 0)
        return false;
    *out = v;
    return true;
}

OtaReject ota_parse_request(const char *json, uint32_t current_version, OtaRequest *r)
{
    int32_t version, port, size;
    char crc_text[16];
    if (!json_get_int(json, "version", &version) || version <= 0 ||
        !json_get_string(json, "host", r->host, sizeof r->host) ||
        !json_get_int(json, "port", &port) || port <= 0 || port > 65535 ||
        !json_get_string(json, "path", r->path, sizeof r->path) || r->path[0] != '/' ||
        !json_get_int(json, "size", &size) || size <= 0 ||
        !json_get_string(json, "crc", crc_text, sizeof crc_text) ||
        !parse_hex32(crc_text, &r->crc))
        return OtaReject::BAD_JSON;

    r->version = static_cast<uint32_t>(version);
    r->port    = static_cast<uint16_t>(port);
    r->size    = static_cast<uint32_t>(size);

    if (r->version <= current_version)
        return OtaReject::DOWNGRADE;      /* also rejects re-installing the same build */
    if (r->size > ota::SLOT_A_SIZE)
        return OtaReject::TOO_BIG;
    return OtaReject::OK;
}

const char *ota_reject_name(OtaReject r)
{
    switch (r) {
    case OtaReject::OK:        return "ok";
    case OtaReject::BAD_JSON:  return "malformed request";
    case OtaReject::DOWNGRADE: return "not newer than running version";
    case OtaReject::TOO_BIG:   return "image larger than slot A";
    }
    return "?";
}
