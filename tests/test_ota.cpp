/* Phase 6 — CRC32, image format, download writer and bootloader decisions,
 * all on a simulated flash. */
#include "doctest.h"
#include "crc32.hpp"
#include "ota/ota_format.hpp"
#include "ota/ota_writer.hpp"
#include "ota/boot_logic.hpp"
#include "fake_flash.hpp"
#include <cstring>
#include <string>
#include <vector>

/* Build a valid image the way the linker + tools/fw_patch.py would. */
static std::vector<uint8_t> make_image(uint32_t version, uint32_t size, uint8_t fill = 0x11)
{
    std::vector<uint8_t> img(size);
    for (uint32_t i = 0; i < size; ++i) img[i] = static_cast<uint8_t>(fill + i * 7);
    FirmwareHeader h{};
    h.magic = ota::FW_MAGIC;
    h.header_version = 1;
    h.fw_version = version;
    h.image_size = size;
    std::strcpy(h.build, "test");
    std::memcpy(&img[ota::HEADER_OFFSET], &h, sizeof h);
    uint32_t crc = fw_image_crc(img.data(), size);
    std::memcpy(&img[FW_HEADER_CRC_OFFSET], &crc, 4);
    return img;
}

static uint32_t header_crc(const std::vector<uint8_t> &img)
{
    uint32_t c;
    std::memcpy(&c, &img[FW_HEADER_CRC_OFFSET], 4);
    return c;
}

static OtaRequest request_for(const std::vector<uint8_t> &img, uint32_t version)
{
    OtaRequest r{};
    r.version = version;
    r.size    = static_cast<uint32_t>(img.size());
    r.crc     = header_crc(img);
    return r;
}

TEST_CASE("CRC-32 check value and incremental use")
{
    CHECK(crc32("123456789", 9) == 0xCBF43926u);
    CHECK(crc32("", 0) == 0u);
    uint32_t c = crc32_update(CRC32_INIT, "1234", 4);
    c = crc32_update(c, "56789", 5);
    CHECK(crc32_final(c) == 0xCBF43926u);
}

TEST_CASE("header layout matches tools/fw_patch.py (offsets are ABI)")
{
    CHECK(offsetof(FirmwareHeader, image_size) == 12);
    CHECK(offsetof(FirmwareHeader, crc32) == 16);
    CHECK(FW_HEADER_CRC_OFFSET == 0x210);
}

TEST_CASE("fw_check_image accepts a good image and pinpoints bad ones")
{
    auto img = make_image(5, 4000);
    CHECK(fw_check_image(img.data(), ota::SLOT_A_SIZE) == FwCheck::OK);

    auto bad = img; bad[3000] ^= 0x01;
    CHECK(fw_check_image(bad.data(), ota::SLOT_A_SIZE) == FwCheck::BAD_CRC);

    auto nohdr = img; nohdr[ota::HEADER_OFFSET] = 0;
    CHECK(fw_check_image(nohdr.data(), ota::SLOT_A_SIZE) == FwCheck::NO_HEADER);

    CHECK(fw_check_image(img.data(), 1000) == FwCheck::BAD_SIZE);
}

TEST_CASE("metadata: valid when filled, invalid when blank or corrupted")
{
    OtaMetadata m;
    ota_meta_fill(&m, ota::SLOT_B_ADDR, 1000, 0x1234, 7);
    CHECK(ota_meta_valid(m));
    OtaMetadata blank;
    std::memset(&blank, 0xFF, sizeof blank);
    CHECK_FALSE(ota_meta_valid(blank));
    m.image_size = 999;                    /* torn write */
    CHECK_FALSE(ota_meta_valid(m));
}

TEST_CASE("MQTT trigger parsing and policy")
{
    const char *j = R"({"version":6,"host":"192.168.1.10","port":8000,"path":"/openpane_v6.bin","size":61234,"crc":"0xDEADBEEF"})";
    OtaRequest r;
    REQUIRE(ota_parse_request(j, 5, &r) == OtaReject::OK);
    CHECK(r.version == 6);
    CHECK(std::string(r.host) == "192.168.1.10");
    CHECK(r.port == 8000);
    CHECK(r.crc == 0xDEADBEEFu);
    CHECK(ota_parse_request(j, 6, &r) == OtaReject::DOWNGRADE);   /* same version */
    CHECK(ota_parse_request(j, 9, &r) == OtaReject::DOWNGRADE);
    CHECK(ota_parse_request(R"({"version":7,"host":"h","port":80,"path":"/x","size":999999,"crc":"1"})", 1, &r)
          == OtaReject::TOO_BIG);
    CHECK(ota_parse_request(R"({"version":7,"host":"h","port":80,"path":"/x","size":10,"crc":"xyz"})", 1, &r)
          == OtaReject::BAD_JSON);
    CHECK(ota_parse_request(R"({"version":7})", 1, &r) == OtaReject::BAD_JSON);
}

TEST_CASE("download → finish → metadata armed; odd size and chunking handled")
{
    FakeFlash f;
    auto img = make_image(6, 5001);         /* not a multiple of 4 */
    OtaWriter w(f);
    REQUIRE(w.begin(request_for(img, 6)));
    for (size_t i = 0; i < img.size(); i += 97)
        REQUIRE(w.write(&img[i], std::min<size_t>(97, img.size() - i)));
    CHECK(w.finish() == OtaResult::OK);
    OtaMetadata m;
    std::memcpy(&m, f.map(ota::METADATA_ADDR), sizeof m);
    CHECK(ota_meta_valid(m));
    CHECK(m.fw_version == 6);
}

TEST_CASE("corrupted download never arms the bootloader")
{
    FakeFlash f;
    auto img = make_image(6, 3000);
    OtaRequest req = request_for(img, 6);
    img[2000] ^= 0x80;                      /* a bit flipped in transit */
    OtaWriter w(f);
    w.begin(req);
    w.write(img.data(), img.size());
    CHECK(w.finish() == OtaResult::CRC_MISMATCH);
    OtaMetadata m;
    std::memcpy(&m, f.map(ota::METADATA_ADDR), sizeof m);
    CHECK_FALSE(ota_meta_valid(m));
}

TEST_CASE("truncated or oversized downloads are rejected")
{
    FakeFlash f;
    auto img = make_image(6, 3000);
    OtaWriter w(f);
    w.begin(request_for(img, 6));
    w.write(img.data(), 2000);
    CHECK(w.finish() == OtaResult::SIZE_MISMATCH);

    OtaWriter w2(f);
    w2.begin(request_for(img, 6));
    w2.write(img.data(), img.size());
    uint8_t extra = 0;
    CHECK_FALSE(w2.write(&extra, 1));
}

TEST_CASE("an image that is valid but not the announced one is rejected")
{
    FakeFlash f;
    auto img   = make_image(6, 3000);
    auto other = make_image(6, 3000, 0x55);
    OtaWriter w(f);
    w.begin(request_for(img, 6));
    w.write(other.data(), other.size());
    CHECK(w.finish() == OtaResult::CRC_MISMATCH);
}

TEST_CASE("bootloader: no update → boots slot A")
{
    FakeFlash f;
    f.place(ota::SLOT_A_ADDR, make_image(5, 4000));
    BootDecision d = boot_decide(f);
    CHECK(d.update == BootUpdate::NONE);
    CHECK(d.slot_a == FwCheck::OK);
}

TEST_CASE("bootloader: pending update is copied B → A and metadata cleared")
{
    FakeFlash f;
    f.place(ota::SLOT_A_ADDR, make_image(5, 4000));
    auto v6 = make_image(6, 6000, 0x42);
    OtaWriter w(f);
    w.begin(request_for(v6, 6));
    w.write(v6.data(), v6.size());
    REQUIRE(w.finish() == OtaResult::OK);

    BootDecision d = boot_decide(f);
    CHECK(d.update == BootUpdate::APPLIED);
    CHECK(d.new_version == 6);
    CHECK(d.slot_a == FwCheck::OK);
    CHECK(std::memcmp(f.map(ota::SLOT_A_ADDR), v6.data(), v6.size()) == 0);
    CHECK(boot_decide(f).update == BootUpdate::NONE);   /* not applied twice */
}

TEST_CASE("bootloader: slot B corrupted after arming → rejected, old firmware boots")
{
    FakeFlash f;
    auto v5 = make_image(5, 4000);
    f.place(ota::SLOT_A_ADDR, v5);
    auto v6 = make_image(6, 6000, 0x42);
    OtaWriter w(f);
    w.begin(request_for(v6, 6));
    w.write(v6.data(), v6.size());
    REQUIRE(w.finish() == OtaResult::OK);
    f.mem[ota::SLOT_B_ADDR - FakeFlash::BASE + 5000] ^= 0xFF;   /* flash went bad */

    BootDecision d = boot_decide(f);
    CHECK(d.update == BootUpdate::REJECTED);
    CHECK(d.slot_a == FwCheck::OK);
    CHECK(std::memcmp(f.map(ota::SLOT_A_ADDR), v5.data(), v5.size()) == 0);
}

TEST_CASE("bootloader: power cut halfway through the copy → next boot finishes it")
{
    FakeFlash f;
    f.place(ota::SLOT_A_ADDR, make_image(5, 4000));
    auto v6 = make_image(6, 8000, 0x42);
    OtaWriter w(f);
    w.begin(request_for(v6, 6));
    w.write(v6.data(), v6.size());
    REQUIRE(w.finish() == OtaResult::OK);

    f.fail_after_programs = 1000;          /* dies after 4000 of 8000 bytes */
    BootDecision d1 = boot_decide(f);
    CHECK(d1.update == BootUpdate::COPY_FAILED);
    CHECK(d1.slot_a != FwCheck::OK);       /* slot A is half-written … */

    f.fail_after_programs = -1;            /* … power returns, reset */
    BootDecision d2 = boot_decide(f);
    CHECK(d2.update == BootUpdate::APPLIED);
    CHECK(d2.slot_a == FwCheck::OK);
    CHECK(std::memcmp(f.map(ota::SLOT_A_ADDR), v6.data(), v6.size()) == 0);
}

TEST_CASE("bootloader: power cut during download → metadata never written, old image boots")
{
    FakeFlash f;
    auto v5 = make_image(5, 4000);
    f.place(ota::SLOT_A_ADDR, v5);
    auto v6 = make_image(6, 8000);
    OtaWriter w(f);
    w.begin(request_for(v6, 6));
    w.write(v6.data(), 3000);              /* …and the power goes */
    BootDecision d = boot_decide(f);
    CHECK(d.update == BootUpdate::NONE);
    CHECK(d.slot_a == FwCheck::OK);
}

TEST_CASE("bootloader: blank chip → no image")
{
    FakeFlash f;
    CHECK(boot_decide(f).slot_a == FwCheck::NO_HEADER);
}

/* ---- End to end: fake ESP8266 → +IPD → HTTP parser → body sink → flash ---*/
#include "net/http_client.hpp"
#include "fake_transport.hpp"

static void sink_to_writer(const uint8_t *d, size_t n, void *ctx)
{
    static_cast<OtaWriter *>(ctx)->write(d, n);
}

TEST_CASE("download over the AT engine streams straight into slot B")
{
    auto img = make_image(7, 3000, 0x33);
    std::string http = "HTTP/1.0 200 OK\r\nContent-Length: 3000\r\n\r\n" +
                       std::string(img.begin(), img.end());   /* binary, contains \r\n, NULs */
    std::string ipd = "\r\nRecv 80 bytes\r\n\r\nSEND OK\r\n";
    for (size_t off = 0; off < http.size(); off += 1460) {     /* ESP splits into TCP segments */
        std::string part = http.substr(off, 1460);
        ipd += "\r\n+IPD," + std::to_string(part.size()) + ":" + part;
    }
    ipd += "CLOSED\r\n";

    FakeTransport t;
    t.on("AT+CIPSTART", "\r\nCONNECT\r\n\r\nOK\r\n");
    t.on("AT+CIPSEND=", "\r\nOK\r\n> ");
    t.on("Connection: close\r\n\r\n", ipd);
    AtEngine at(t);

    FakeFlash f;
    OtaWriter w(f);
    REQUIRE(w.begin(request_for(img, 7)));
    HttpResponse resp(nullptr, 0);           /* no RAM buffer at all */
    resp.set_body_sink(sink_to_writer, &w);

    CHECK(http_get(at, "pc", 8000, "/openpane_v7.bin", resp, 5000) == HttpError::NONE);
    CHECK(resp.body_total() == 3000);
    CHECK(w.finish() == OtaResult::OK);
    CHECK(boot_decide(f).update == BootUpdate::APPLIED);
}
