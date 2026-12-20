#pragma once
// Wi-Fi serial console: a Stream that writes to both USB-serial (Serial) and one TCP
// client on port 23, and reads from either. Use Console instead of Serial in sketches.
//
// Connect from the PC with:
//   pio device monitor -e <sketch>                       (defaults to the board over Wi-Fi)
//   pio device monitor --port socket://telescope-tracker.local:23
// or any raw TCP / telnet client (PuTTY: connection type "Raw", port 23).
//
// No authentication: anyone on your network can connect while the board is up.

#include <Arduino.h>

class NetConsole : public Stream {
public:
    static constexpr uint16_t kPort = 23;

    // Called by OtaSupport once Wi-Fi is up, then periodically from its task.
    void beginServer();
    void service();

    bool clientConnected();

    // Stream / Print
    int available() override;
    int read() override;
    int peek() override;
    void flush() override;
    size_t write(uint8_t c) override;
    size_t write(const uint8_t *buffer, size_t size) override;
    using Print::write;
};

extern NetConsole Console;
