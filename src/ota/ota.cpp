/* ---------------------------------------------------------------------------
 * ota.cpp — see ota.hpp.
 * ------------------------------------------------------------------------- */

#include "ota/ota.hpp"
#include "ota/boot_info.hpp"
#include "ota/boot_logic.hpp"
#include "drivers/flash.hpp"
#include "drivers/iwdg.hpp"
#include "net/http_client.hpp"
#include "display/display.hpp"
#include "logger.hpp"
#include "rtos.hpp"
#include "version.hpp"
#include "stm32f4xx.h"
#include <stdio.h>

static OtaRequest    request;
static volatile bool pending = false;

static FlashIoStm32  flash;
static OtaWriter     writer(flash);

const char *ota_on_message(const char *payload)
{
    OtaRequest r;
    OtaReject rej = ota_parse_request(payload, FW_VERSION, &r);
    if (rej != OtaReject::OK)
        return ota_reject_name(rej);
    if (pending)
        return "already pending";
    request = r;
    pending = true;   /* net_task picks it up at the top of its loop */
    return "accepted";
}

bool ota_pending(void) { return pending; }

/* ---- Download ------------------------------------------------------------*/

struct Progress {
    uint32_t next_log;
};

/* HTTP body bytes → flash. Called from inside http_get (net_task). */
static void body_sink(const uint8_t *data, size_t len, void *ctx)
{
    auto *p = static_cast<Progress *>(ctx);
    writer.write(data, len);              /* errors are latched; finish() reports them */
    if (writer.written() >= p->next_log) {
        log_printf("[ota] %lu / %lu bytes\r\n", writer.written(), request.size);
        p->next_log += 16 * 1024;
        iwdg_kick();                      /* progress = alive */
    }
}

OtaResult ota_download(AtEngine &at)
{
    pending = false;
    log_printf("[ota] v%lu -> v%lu: http://%s:%u%s (%lu bytes, crc 0x%08lX)\r\n",
               static_cast<unsigned long>(FW_VERSION), request.version, request.host,
               static_cast<unsigned>(request.port), request.path, request.size, request.crc);

    /* Erase slot B FIRST: 2 × 128 KB takes 2–4 s during which the CPU
     * stalls and UART bytes would be lost. Nothing is arriving yet. */
    log_printf("[ota] erasing slot B...\r\n");
    iwdg_kick();
    uint32_t t0 = kernel_ticks();
    if (!writer.begin(request)) {
        log_printf("[ota] erase failed, FLASH_SR=0x%02lX\r\n", flash.last_error());
        return OtaResult::FLASH_ERROR;
    }
    at.flush_input();                     /* drop anything garbled during the stall */
    log_printf("[ota] erased in %lu ms, downloading\r\n", kernel_ticks() - t0);

    /* No body buffer: everything goes through the sink. */
    HttpResponse resp(nullptr, 0);
    Progress     prog{16 * 1024};
    resp.set_body_sink(body_sink, &prog);

    t0 = kernel_ticks();
    HttpError err = http_get(at, request.host, request.port, request.path, resp, 120000);
    log_printf("[ota] GET -> %s, HTTP %d, %lu bytes in %lu ms\r\n", http_error_name(err),
               resp.status(), resp.body_total(), kernel_ticks() - t0);
    if (err != HttpError::NONE || resp.status() != 200) {
        writer.finish();                  /* close the writer; metadata stays blank */
        return OtaResult::DOWNLOAD_FAILED;
    }

    OtaResult r = writer.finish();
    log_printf("[ota] verify: %s\r\n", ota_result_name(r));
    return r;
}

[[noreturn]] void ota_reboot(void)
{
    /* A reset in the middle of an e-paper refresh does no damage, but it
     * leaves a half-updated image on the screen until the next frame. */
    for (int i = 0; i < 60 && display_is_busy(); ++i) {
        iwdg_kick();
        task_delay(1000);
    }
    log_printf("[ota] rebooting into the bootloader\r\n");
    task_delay(100);                      /* let the log line drain */
    NVIC_SystemReset();
}

/* ---- Boot report ---------------------------------------------------------*/

static char summary[32];

void ota_boot_init(void)
{
    BootInfo *bi = boot_info();
    summary[0] = '\0';
    if (bi->magic != BOOT_INFO_MAGIC)
        return;                           /* power-on, or no bootloader (plain build) */
    switch (static_cast<BootUpdate>(bi->update)) {
    case BootUpdate::APPLIED:
        snprintf(summary, sizeof summary, "applied v%lu", bi->new_version);
        break;
    case BootUpdate::REJECTED:
        snprintf(summary, sizeof summary, "rejected (slot B bad)");
        break;
    case BootUpdate::COPY_FAILED:
        snprintf(summary, sizeof summary, "copy failed");
        break;
    case BootUpdate::NONE:
        break;
    }
    bi->update = static_cast<uint8_t>(BootUpdate::NONE);   /* report once */
}

const char *ota_boot_summary(void) { return summary; }
