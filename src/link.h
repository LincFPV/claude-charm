// Bluetooth LE link to the Claude desktop app (Hardware Buddy protocol, Nordic UART service).
// The link is bonded and encrypted: the desktop has to type the 6-digit code shown on the charm.
#pragma once
#include <Arduino.h>
#include <string>

void linkBegin(const char *name);
void linkTick();
bool linkConnected();
bool linkSecure();
uint32_t linkPasskey();                // non-zero while a code should be on screen
bool linkReadLine(std::string &line);  // one complete JSON line, without the newline
void linkSend(const std::string &json);
void linkForget();
void linkDiag(Print &out);  // recent connection events, for finding pairing problems
