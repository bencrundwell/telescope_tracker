#include "Console.h"

#include <WiFi.h>

NetConsole Console;

namespace {

WiFiServer g_server(NetConsole::kPort);
WiFiClient g_client;
bool g_serverStarted = false;

// The client is touched by the OTA task (accepting) and the sketch (reading/writing).
SemaphoreHandle_t g_lock = xSemaphoreCreateRecursiveMutex();

struct Lock {
    Lock() { xSemaphoreTakeRecursive(g_lock, portMAX_DELAY); }
    ~Lock() { xSemaphoreGiveRecursive(g_lock); }
};

bool clientUp() { return g_client && g_client.connected(); }

}  // namespace

void NetConsole::beginServer()
{
    Lock lock;
    if (g_serverStarted) {
        return;
    }
    g_server.begin();
    g_server.setNoDelay(true);
    g_serverStarted = true;
}

void NetConsole::service()
{
    Lock lock;
    if (!g_serverStarted || !g_server.hasClient()) {
        return;
    }
    // One client at a time: a new connection replaces the old one.
    if (clientUp()) {
        g_client.println("\r\n[console] another client connected, closing this one");
        g_client.stop();
    }
    g_client = g_server.available();
    g_client.setNoDelay(true);
    g_client.printf("[console] connected to %s (%s)\r\n", WiFi.getHostname(),
                    WiFi.localIP().toString().c_str());
    Serial.printf("[console] client connected from %s\n",
                  g_client.remoteIP().toString().c_str());
}

bool NetConsole::clientConnected()
{
    Lock lock;
    return clientUp();
}

int NetConsole::available()
{
    Lock lock;
    return Serial.available() + (clientUp() ? g_client.available() : 0);
}

int NetConsole::read()
{
    if (Serial.available()) {
        return Serial.read();
    }
    Lock lock;
    return clientUp() ? g_client.read() : -1;
}

int NetConsole::peek()
{
    if (Serial.available()) {
        return Serial.peek();
    }
    Lock lock;
    return clientUp() ? g_client.peek() : -1;
}

// Only Serial is flushed: WiFiClient::flush() discards unread input on this core.
void NetConsole::flush() { Serial.flush(); }

size_t NetConsole::write(uint8_t c) { return write(&c, 1); }

size_t NetConsole::write(const uint8_t *buffer, size_t size)
{
    Serial.write(buffer, size);
    Lock lock;
    if (clientUp()) {
        g_client.write(buffer, size);
    }
    return size;
}
