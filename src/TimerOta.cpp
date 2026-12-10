#include "TimerOta.h"

#include <Arduino.h>
#include <WebServer.h>
#include <esp_ota_ops.h>
#include <atomic>



namespace {
constexpr char kBoardPrefix[] = "STICKIR-OTA:" "sticks3-tv" ":";
constexpr char kFirmwareIdentity[] = "STICKIR-OTA:" "sticks3-tv" ":" TIMER_VERSION;
constexpr uint32_t kConfirmMs = 60000;
enum class State { Idle, WaitingForButton, Armed, Uploading, Restarting };
std::atomic<State> state{State::Idle};
std::atomic<uint32_t> armedAt{0};
char uploadToken[33]{};

State currentState()
{
    auto current = state.load();
    if ((current == State::Armed || current == State::WaitingForButton) &&
        millis() - armedAt.load() >= kConfirmMs) {
        state.compare_exchange_strong(current, State::Idle);
        return state.load();
    }
    return current;
}

struct Upload {
    esp_ota_handle_t handle = 0;
    const esp_partition_t* target = nullptr;
    size_t prefixBytes = 0;
    size_t written = 0;
    bool matchesBoard = false;
    bool running = false;
    bool ended = false;
    const char* error = "Upload not authorized";

    void fail(const char* message)
    {
        if (running) {
            esp_ota_abort(handle);
            running = false;
        }
        state.store(State::Idle);
        error = message;
    }

    void scan(const uint8_t* bytes, size_t length)
    {
        for (size_t i = 0; i < length && !matchesBoard; ++i) {
            if (bytes[i] == kBoardPrefix[prefixBytes]) {
                ++prefixBytes;
                matchesBoard = prefixBytes == sizeof(kBoardPrefix) - 1;
            } else {
                prefixBytes = bytes[i] == kBoardPrefix[0] ? 1 : 0;
            }
        }
    }
};
Upload upload;
}

const char* timerFirmwareVersion()
{
    // Keep the entire identity string in the binary for OTA model checks.
    const char* volatile identity = kFirmwareIdentity;
    return identity + sizeof(kBoardPrefix) - 1;
}

bool timerOtaConfirmButton()
{
    auto waiting = currentState();
    if (waiting != State::WaitingForButton) {
        return false;
    }
    armedAt.store(millis());
    return state.compare_exchange_strong(waiting, State::Armed);
}

bool timerOtaActive() { return currentState() != State::Idle; }

bool timerOtaWaiting() { return currentState() == State::WaitingForButton; }

void timerOtaInstallRoutes(WebServer& server)
{
    server.on("/api/ota", HTTP_GET, [&server] {
        const auto status = currentState();
        const auto* target = esp_ota_get_next_update_partition(nullptr);
        const auto* running = esp_ota_get_running_partition();
        const bool available = target && running && target->address != running->address;
        char json[160];
        snprintf(json, sizeof(json), "{\"model\":\"%s\",\"version\":\"%s\",\"available\":%s,\"armed\":%s}",
                 "sticks3-tv", timerFirmwareVersion(), available ? "true" : "false",
                 status == State::Armed ? "true" : "false");
        server.sendHeader("Cache-Control", "no-store");
        server.send(200, "application/json", json);
    });
    server.on("/api/ota/arm", HTTP_POST, [&server] {
        if (server.header("X-StickS3") != "1") {
            server.send(403, "text/plain", "Confirmation required");
            return;
        }
        if (currentState() != State::Idle || !esp_ota_get_next_update_partition(nullptr)) {
            server.send(409, "text/plain", "OTA slot unavailable or confirmation pending");
            return;
        }
        uint8_t randomBytes[16];
        esp_fill_random(randomBytes, sizeof(randomBytes));
        for (size_t i = 0; i < sizeof(randomBytes); ++i) {
            snprintf(uploadToken + 2 * i, 3, "%02x", randomBytes[i]);
        }
        armedAt.store(millis());
        state.store(State::WaitingForButton);
        server.sendHeader("Cache-Control", "no-store");
        server.send(200, "text/plain", uploadToken);
    });
    server.on("/api/ota/upload", HTTP_POST, [&server] {
        if (!upload.running || !upload.ended || !upload.matchesBoard) {
            const char* error = upload.running && !upload.matchesBoard
                ? "Firmware model does not match StickS3 TV timer" : upload.error;
            upload.fail(error);
            server.send(400, "text/plain", error);
            return;
        }
        upload.running = false;
        if (esp_ota_end(upload.handle) != ESP_OK ||
            
            esp_ota_set_boot_partition(upload.target) != ESP_OK) {
            upload.fail("Firmware validation or activation failed");
            server.send(400, "text/plain", upload.error);
            return;
        }
        state.store(State::Restarting);
        server.send(200, "text/plain", "Firmware verified, restarting");
        delay(350);
        ESP.restart();
    }, [&server] {
        auto& part = server.upload();
        switch (part.status) {
            case UPLOAD_FILE_START: {
                if (upload.running) {
                    upload.fail("Only one firmware file is allowed");
                    return;
                }
                upload = Upload{};
                if (server.header("X-StickS3") != "1" ||
                    server.header("X-Ota-Token") != uploadToken ||
                    currentState() != State::Armed || part.name != "firmware") {
                    return;
                }
                upload.target = esp_ota_get_next_update_partition(nullptr);
                const auto* active = esp_ota_get_running_partition();
                const auto* boot = esp_ota_get_boot_partition();
                if (!upload.target || !active || !boot || upload.target->address == active->address ||
                    upload.target->address == boot->address) {
                    upload.fail("OTA slot is busy");
                    return;
                }
                state.store(State::Uploading);
                if (esp_ota_begin(upload.target, OTA_SIZE_UNKNOWN, &upload.handle) != ESP_OK) {
                    upload.fail("Cannot open OTA slot");
                    return;
                }
                upload.running = true;
                upload.error = "Upload incomplete";
                break;
            }
            case UPLOAD_FILE_WRITE:
                if (upload.running) {
                    if (part.currentSize > upload.target->size - upload.written ||
                        esp_ota_write(upload.handle, part.buf, part.currentSize) != ESP_OK) {
                        upload.fail("Image too large or write failed");
                        return;
                    }
                    upload.written += part.currentSize;
                    upload.scan(part.buf, part.currentSize);
                }
                break;
            case UPLOAD_FILE_END:
                upload.ended = upload.running;
                break;
            case UPLOAD_FILE_ABORTED:
                if (upload.running) upload.fail("Upload interrupted");
                break;
        }
    });
}
